#include "assets.hpp"
#include "core/catalog.hpp"
#include "core/equipment.hpp"
#include "core/hunt.hpp"
#include "core/projectiles.hpp"
#include "core/saves.hpp"
#include "profile/profile_adapter.hpp"
#include "profile/sandbox_io.hpp"
#include "ui/career_flow.hpp"
#include "ui/dinopedia.hpp"
#include "ui/menu_controller.hpp"
#include "ui/screen_models.hpp"
#include "ui/session_bridge.hpp"
#include "ui/store_assets.hpp"
#include "ui/trophy_room.hpp"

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
    expectThrow([] { SandboxRoot::fromPath("C:\\Users\\x\\AppData"); },
                "trailing AppData path must fail");
    expectThrow([] { SandboxRoot::fromPath("C:\\Users\\x\\AppData\\Local\\Temp\\AppData\\Roaming\\PP"); },
                "AppData/Roaming even under Temp must fail");
    expectThrow([] { SandboxRoot::fromPath("C:\\GameVault\\Primal Prey"); },
                "GameVault path must fail");
    expectThrow([] { SandboxRoot::fromPath("h:/gamevault/primalprey/saves"); },
                "mixed-case forward-slash GameVault path must fail");
    expectThrow([] { SandboxRoot::fromPath("%APPDATA%\\PrimalPrey"); },
                "unexpanded %APPDATA% must fail");
    expectThrow([] { SandboxRoot::fromPath("%LOCALAPPDATA%\\PrimalPrey"); },
                "unexpanded %LOCALAPPDATA% must fail");
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    if (const char* appData = std::getenv("APPDATA"); appData != nullptr && appData[0] != '\0') {
        expectThrow([&] { SandboxRoot::fromPath(std::filesystem::path(appData) / "PrimalPreySandbox"); },
                    "expanded APPDATA path must fail");
    }
    if (const char* localAppData = std::getenv("LOCALAPPDATA");
        localAppData != nullptr && localAppData[0] != '\0') {
        expectThrow([&] { SandboxRoot::fromPath(std::filesystem::path(localAppData) / "PrimalPreySandbox"); },
                    "expanded LOCALAPPDATA path must fail");
    }
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

    expectThrow([] { SandboxRoot::validateComponent(""); }, "empty component must fail");
    expectThrow([] { SandboxRoot::validateComponent("."); }, "dot component must fail");
    expectThrow([] { SandboxRoot::validateComponent(".."); }, "dotdot component must fail");
    expectThrow([] { SandboxRoot::validateComponent("a/b"); }, "slash component must fail");
    expectThrow([] { SandboxRoot::validateComponent("a\\b"); }, "backslash component must fail");
    expectThrow([] { SandboxRoot::validateComponent("a:b"); }, "colon component must fail");
    expectThrow([] { SandboxRoot::validateComponent("trail."); }, "trailing dot must fail");
    expectThrow([] { SandboxRoot::validateComponent("bad<name"); }, "angle bracket component must fail");
    expectThrow([] { SandboxRoot::validateComponent("bad>name"); }, "gt bracket component must fail");
    expectThrow([] { SandboxRoot::validateComponent("bad\"name"); }, "quote component must fail");
    expectThrow([] { SandboxRoot::validateComponent("bad|name"); }, "pipe component must fail");
    expectThrow([] { SandboxRoot::validateComponent("bad?name"); }, "question mark component must fail");
    expectThrow([] { SandboxRoot::validateComponent("bad*name"); }, "asterisk component must fail");
    expectThrow([] { SandboxRoot::validateComponent("CON"); }, "CON reserved name must fail");
    expectThrow([] { SandboxRoot::validateComponent("nul"); }, "nul reserved name must fail");
    expectThrow([] { SandboxRoot::validateComponent("COM1.txt"); }, "COM1.txt reserved name must fail");
    expectThrow([] { SandboxRoot::validateComponent("lpt9.dat"); }, "lpt9.dat reserved name must fail");
    SandboxRoot::validateComponent("CONX");
    SandboxRoot::validateComponent("Hunter_01");

    expectThrow([] { SandboxRoot::fromPath("C:\\Users\\x\\AppData\\"); },
                "trailing backslash AppData path must fail");
    expectThrow([] { SandboxRoot::fromPath("C:/Users\\x/AppData/Roaming\\"); },
                "mixed-slash trailing AppData/Roaming path must fail");
    expectThrow([] { SandboxRoot::fromPath("h:\\gamevault/Primal Prey\\"); },
                "mixed-slash trailing GameVault path must fail");

    ScopedTempDir tmp("safety");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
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

void testProfileAdapterAndTrophyRoom() {
    using namespace pp::ui;

    ScopedTempDir tmp("adapter");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    pp::profile::SandboxProfileStore store(root);

    const std::string missionsText =
        "object Mission\n{\n  set mapname \"cretaceous13.zon\"\n}\n"
        "object Mission11:Mission\n{\n"
        "  set name \"Art Research\"\n"
        "  set trigger1 \"Gastonia 300 dontCare 1 1 13 0 0 0 0 1 0\"\n"
        "}\n";
    const std::string projectilesText =
        "object Projectile\n{\n  set DmgType 1\n}\n"
        "object TrankProj:Projectile\n{\n  set Name \"Tranq Pistol\"\n  set Desc \"Stuns dinos.\"\n  set Price 200\n  set BaseEpisode 1\n  set SubEpisode 1\n}\n";
    const std::string equipText =
        "object Binoculars\n{\n  set Name \"Binoculars\"\n  set Price 100\n  set BaseEpisode 1\n  set SubEpisode 1\n}\n";

    const auto catalog = CareerCatalog::build(
        pp::parseMissionScript(missionsText),
        pp::parseProjectileScript(projectilesText),
        pp::parseEquipmentScript(equipText));

    CareerFlow flow;
    HunterProfileState hunter;
    hunter.name = "AdapterHunter";
    hunter.credits = 1000;
    hunter.unlockedEpisode = {1, 2};
    pp::require(flow.selectProfile(hunter).ok, "adapter select profile");
    pp::require(flow.transitionTo(ScreenId::ContractSelect).ok, "adapter ContractSelect");
    pp::require(flow.selectContract(catalog, "Mission11").ok, "adapter select Mission11");
    pp::require(flow.transitionTo(ScreenId::LoadoutStore).ok, "adapter LoadoutStore");
    pp::require(flow.purchaseItem(catalog, StoreItem::Kind::Weapon, "TrankProj").ok, "adapter buy TrankProj");
    pp::require(flow.equipWeapon("TrankProj").ok, "adapter equip TrankProj");
    pp::require(flow.purchaseItem(catalog, StoreItem::Kind::Equipment, "Binoculars").ok, "adapter buy Binoculars");
    pp::require(flow.equipEquipment("Binoculars", true).ok, "adapter equip Binoculars");
    pp::require(flow.enterHuntBriefing().ok, "adapter briefing");
    pp::require(flow.transitionTo(ScreenId::Loading).ok, "adapter loading");
    pp::require(flow.transitionTo(ScreenId::InHunt).ok, "adapter in hunt");

    PostHuntOutcome outcome;
    outcome.succeeded = true;
    outcome.missionObjectName = "Mission11";
    outcome.prizeMoney = 350;
    outcome.elapsedSeconds = 95;
    outcome.trophy = TrophyRecord{"Gastonia", "male", 4200, "cretaceous13.zon", "Art Research"};
    pp::require(pp::profile::finishHuntAndSave(store, flow, outcome).ok, "finishHuntAndSave");
    pp::profile::saveEpisodeProgress(store, *flow.activeProfile(), "ZyXwV");

    // Reload from config.cfg last_hunter and verify lossless persistence.
    const auto reloaded = pp::profile::loadLastHunterProfile(store);
    pp::require(reloaded.has_value(), "loadLastHunterProfile returned profile");
    pp::require(reloaded->name == "AdapterHunter", "reloaded name");
    pp::require(reloaded->credits == 1050, "reloaded credits (1000-200-100+350)");
    pp::require(reloaded->totalEarned == 350, "reloaded totalEarned");
    pp::require(reloaded->unlockedEpisode.baseEpisode == 1 &&
                    reloaded->unlockedEpisode.subEpisode == 2,
                "reloaded unlocked episode");
    pp::require(reloaded->equippedWeaponId == "TrankProj", "reloaded equipped weapon");
    pp::require(reloaded->ownedWeapons.count("TrankProj") == 1u, "reloaded owned weapon");
    pp::require(reloaded->equippedEquipmentIds.count("Binoculars") == 1u, "reloaded equipped equipment");
    pp::require(reloaded->completedMissions.count("Mission11") == 1u, "reloaded completed mission");
    pp::require(reloaded->trophies.size() == 1u &&
                    reloaded->trophies[0].species == "Gastonia" &&
                    reloaded->trophies[0].weight == 4200,
                "reloaded trophy record");

    const auto trophyDoc = store.loadTrophies("AdapterHunter");
    pp::require(trophyDoc.has_value() &&
                    trophyDoc->status == pp::TrophyStatus::observedSixLine &&
                    trophyDoc->observed->firstWord == "Gastonia",
                "trophies.txt written by adapter");
    const auto ep = store.loadEpisodeMarker("AdapterHunter", 1, 2);
    pp::require(ep.has_value() && ep->token == "ZyXwV", "ep12.dat written by adapter");

    // TrophyRoomGallery checks
    std::vector<TrophyRecord> list = {
        {"Gastonia", "female", 3800, "cretaceous13.zon", "Art Research"},
        {"Gastonia", "male", 4500, "cretaceous13.zon", "Trophy Hunt"},
        {"TRex", "male", 15000, "cretaceous13.zon", "Apex"},
    };
    const auto gallery = TrophyRoomGallery::build(list);
    pp::require(gallery.totalCount() == 3u, "gallery totalCount");
    pp::require(gallery.speciesCount() == 2u, "gallery speciesCount");
    const auto* s1 = gallery.findBySlot(1);
    pp::require(s1 != nullptr &&
                    s1->signAssetKey == "ssm:trophy_sign_gastonia" &&
                    s1->isPersonalBestForSpecies &&
                    s1->weightLabel == "4500 lbs",
                "gallery slot 1 personal best sign");
    const auto* s0 = gallery.findBySlot(0);
    pp::require(s0 != nullptr && !s0->isPersonalBestForSpecies, "gallery slot 0 not best");
    pp::require(gallery.signsForSpecies("gastonia").size() == 2u, "gallery case-insensitive filter");
    pp::require(gallery.heaviestForSpecies("TRex") != nullptr &&
                    gallery.heaviestForSpecies("TRex")->trophy.weight == 15000,
                "gallery heaviestForSpecies");
}

void testDinopediaSynthetic() {
    using namespace pp::ui;

    const std::string text =
        "object Dinosaur\n{\n"
        "  set WalkSpeed 1.5\n"
        "  set RunSpeed 4.0\n"
        "  set NumLegs 4\n"
        "  set Carnivore false\n"
        "  set Weight \"1000:2000:1500:2500:1000:2000:1500:2500\"\n"
        "}\n"
        "object Carnivore:Dinosaur\n{\n"
        "  set Carnivore true\n"
        "}\n"
        "object TestRaptor:Carnivore\n{\n"
        "  set Desc \"Fast pack hunter.\"\n"
        "  set RunSpeed 9.5\n"
        "  set NumLegs 2\n"
        "  set HerdSize \"2:5\"\n"
        "}\n"
        "object TestTrike:Dinosaur\n{\n"
        "  set Desc \"Horned herbivore.\"\n"
        "}\n";

    const auto dinoCat = DinopediaCatalog::buildFromSss(text);
    pp::require(dinoCat.cards().size() == 2u, "synthetic dinopedia excludes abstract bases");
    const auto* raptor = dinoCat.find("testraptor");
    pp::require(raptor != nullptr && raptor->isCarnivore &&
                    raptor->walkSpeed == 1.5 && raptor->runSpeed == 9.5 &&
                    raptor->numLegs == 2 && raptor->herdSizeMin == 2 && raptor->herdSizeMax == 5 &&
                    raptor->weightLbs.valid && raptor->weightLbs.minValue() == 1000 &&
                    raptor->weightLbs.maxValue() == 2500 &&
                    raptor->description == "Fast pack hunter.",
                "dinopedia inheritance & stat range parsing");
    pp::require(dinoCat.filterByDiet(true).size() == 1u, "dinopedia carnivore filter");
    pp::require(dinoCat.filterByDiet(false).size() == 1u, "dinopedia herbivore filter");
}

void testProgressionTrophySortingAndScreenModels() {
    using namespace pp::ui;

    // EpisodeRank progression
    EpisodeRank rank{1, 1};
    pp::require(rank.advance() && rank == EpisodeRank{1, 2}, "1.1 -> 1.2");
    pp::require(rank.advance() && rank == EpisodeRank{1, 3}, "1.2 -> 1.3");
    pp::require(rank.advance() && rank == EpisodeRank{2, 1}, "1.3 -> 2.1");
    rank = EpisodeRank{4, 3};
    pp::require(!rank.advance() && rank == EpisodeRank{4, 3}, "4.3 caps advance");

    const std::string missionsText =
        "object Mission\n{\n  set mapname \"cretaceous13.zon\"\n}\n"
        "object Mission11:Mission\n{\n"
        "  set name \"Starter\"\n"
        "  set trigger1 \"Gastonia 200 dontCare 1 1 13 0 0 0 0 1 0\"\n"
        "}\n"
        "object Mission21:Mission\n{\n"
        "  set name \"Episode Two\"\n"
        "  set trigger1 \"TRex 800 dontCare 1 1 13 0 0 0 0 1 0\"\n"
        "}\n";
    const std::string projectilesText =
        "object Projectile\n{\n  set DmgType 1\n}\n"
        "object TrankProj:Projectile\n{\n  set Name \"Tranq Pistol\"\n  set Price 200\n  set BaseEpisode 1\n  set SubEpisode 1\n}\n"
        "object PlasmaProj:Projectile\n{\n  set Name \"Plasma Gun\"\n  set Price 900\n  set BaseEpisode 2\n  set SubEpisode 1\n}\n";
    const std::string equipText =
        "object CoverScent\n{\n  set Name \"Cover Scent\"\n  set Price 150\n  set BaseEpisode 1\n  set SubEpisode 1\n}\n";
    const std::string dinosText =
        "object Dinosaur\n{\n  set Carnivore false\n  set Weight \"100:200:150:250:100:200:150:250\"\n}\n"
        "object Carnivore:Dinosaur\n{\n  set Carnivore true\n}\n"
        "object AlphaRaptor:Carnivore\n{\n  set Desc \"Pack hunter.\"\n}\n"
        "object BetaStego:Dinosaur\n{\n  set Desc \"Plated grazer.\"\n}\n";

    const auto catalog = CareerCatalog::build(
        pp::parseMissionScript(missionsText),
        pp::parseProjectileScript(projectilesText),
        pp::parseEquipmentScript(equipText));
    const auto dinos = DinopediaCatalog::buildFromSss(dinosText);

    CareerFlow flow;
    // MainMenu before profile selection disables Contracts & Trophy Room
    const auto mainNoProfile = buildMainMenuView(flow);
    pp::require(mainNoProfile.findAction("contracts") != nullptr &&
                    !mainNoProfile.findAction("contracts")->enabled,
                "main menu contracts disabled without profile");
    pp::require(mainNoProfile.findAction("trophy_room") != nullptr &&
                    !mainNoProfile.findAction("trophy_room")->enabled,
                "main menu trophy room disabled without profile");

    HunterProfileState profile;
    profile.name = "ViewModelHunter";
    profile.credits = 500;
    pp::require(flow.selectProfile(profile).ok, "vm select profile");
    pp::require(flow.transitionTo(ScreenId::ContractSelect).ok, "vm to ContractSelect");

    const auto mainWithProfile = buildMainMenuView(flow);
    pp::require(mainWithProfile.findAction("contracts")->enabled &&
                    mainWithProfile.findAction("trophy_room")->enabled,
                "main menu actions enabled with profile");

    const auto profileVm = buildProfileSelectView({"Alpha", "ViewModelHunter"}, "ViewModelHunter", "Alpha");
    pp::require(profileVm.rows.size() == 2u &&
                    profileVm.findRow("ViewModelHunter")->selected &&
                    profileVm.findRow("Alpha")->badge == "Last",
                "profile select view badges");

    // Gated contract listing & selection
    pp::require(flow.availableContracts(catalog, true).size() == 1u, "only Mission11 unlocked at 1.1");
    pp::require(!flow.selectContract(catalog, "Mission21", true).ok, "gated select rejects Mission21");
    const auto contractsVm = buildContractSelectView(flow, catalog, true);
    pp::require(contractsVm.findRow("Mission11") != nullptr &&
                    !contractsVm.findRow("Mission11")->locked &&
                    contractsVm.findRow("Mission21") != nullptr &&
                    contractsVm.findRow("Mission21")->locked,
                "contract select view shows locked Mission21");

    pp::require(flow.unlockNextEpisode() && flow.activeProfile()->unlockedEpisode == EpisodeRank{1, 2},
                "unlockNextEpisode 1.1 -> 1.2");
    pp::require(flow.unlockEpisode({2, 1}) && flow.activeProfile()->unlockedEpisode == EpisodeRank{2, 1},
                "unlockEpisode advances to 2.1");
    pp::require(!flow.unlockEpisode({1, 3}) && flow.activeProfile()->unlockedEpisode == EpisodeRank{2, 1},
                "unlockEpisode is monotonic");
    pp::require(flow.availableContracts(catalog, true).size() == 2u, "both contracts unlocked at 2.1");
    pp::require(flow.selectContract(catalog, "Mission21", true).ok, "gated select accepts Mission21");

    // Loadout store view: TrankProj affordable, PlasmaProj locked by credits
    const auto storeVm = buildLoadoutStoreView(flow, catalog);
    pp::require(storeVm.findRow("TrankProj") != nullptr && !storeVm.findRow("TrankProj")->locked,
                "TrankProj affordable in store view");
    pp::require(storeVm.findRow("PlasmaProj") != nullptr && storeVm.findRow("PlasmaProj")->locked,
                "PlasmaProj locked by credits in store view");
    pp::require(flow.purchaseItem(catalog, StoreItem::Kind::Weapon, "TrankProj").ok, "buy TrankProj");
    pp::require(flow.equipWeapon("TrankProj").ok, "equip TrankProj");
    pp::require(flow.enterHuntBriefing().ok, "enter briefing");

    const auto briefingVm = buildHuntBriefingView(flow);
    pp::require(briefingVm.title == "Episode Two" &&
                    briefingVm.findRow("weapon") != nullptr &&
                    briefingVm.findRow("weapon")->title == "TrankProj",
                "briefing view populated");

    pp::require(flow.transitionTo(ScreenId::Loading).ok, "vm loading");
    pp::require(flow.transitionTo(ScreenId::InHunt).ok, "vm in hunt");
    PostHuntOutcome outcome;
    outcome.succeeded = true;
    outcome.missionObjectName = "Mission21";
    outcome.prizeMoney = 800;
    outcome.elapsedSeconds = 110;
    outcome.trophy = TrophyRecord{"TRex", "male", 14000, "cretaceous13.zon", "Episode Two"};
    pp::require(flow.finishHunt(outcome).ok, "vm finish hunt");

    const auto summaryVm = buildPostHuntSummaryView(flow);
    pp::require(summaryVm.title == "Mission Complete" && summaryVm.rows.size() == 1u &&
                    summaryVm.rows[0].value == "14000 lbs",
                "post-hunt summary view populated");

    // TrophyRoomGallery sorting, personalBests, and filtering
    std::vector<TrophyRecord> trophies = {
        {"Gastonia", "female", 3500, "cretaceous13.zon", "M1"},
        {"TRex", "male", 14000, "cretaceous13.zon", "M2"},
        {"Gastonia", "male", 4200, "cretaceous13.zon", "M3"},
    };
    const auto gallery = TrophyRoomGallery::build(trophies);
    const auto byWeight = gallery.sortedSigns(TrophySortOrder::WeightDescending);
    pp::require(byWeight.size() == 3u && byWeight[0]->trophy.weight == 14000 &&
                    byWeight[1]->trophy.weight == 4200 && byWeight[2]->trophy.weight == 3500,
                "sortedSigns WeightDescending");
    const auto bySpecies = gallery.sortedSigns(TrophySortOrder::SpeciesAscending);
    pp::require(bySpecies.size() == 3u && bySpecies[0]->trophy.species == "Gastonia" &&
                    bySpecies[0]->trophy.weight == 4200 && bySpecies[2]->trophy.species == "TRex",
                "sortedSigns SpeciesAscending");
    pp::require(gallery.personalBests().size() == 2u, "personalBests count");
    pp::require(gallery.filter("gastonia", "male", 4000).size() == 1u, "trophy filter species/sex/weight");

    const auto trophyVm = buildTrophyRoomView(gallery, TrophySortOrder::WeightDescending);
    pp::require(trophyVm.rows.size() == 3u && trophyVm.rows[0].title == "TRex" &&
                    trophyVm.rows[0].badge == "Best",
                "trophy room view model sorted");

    const auto trophyZeroVm = buildTrophyRoomView(gallery, TrophySortOrder::WeightDescending, "NoSuchSpecies");
    bool hasShowingZero = false;
    for (const auto& line : trophyZeroVm.summaryLines) {
        if (line == "Showing: 0") {
            hasShowingZero = true;
            break;
        }
    }
    pp::require(trophyZeroVm.rows.empty() && hasShowingZero &&
                    trophyZeroVm.findAction("clear_filter") != nullptr &&
                    trophyZeroVm.findAction("clear_filter")->enabled,
                "trophy room zero-result filter shows Showing: 0 and enables clear_filter");

    // TrophyRoomGallery edge cases: zero/negative weights and hyphenated species names.
    const std::vector<TrophyRecord> edgeTrophies = {
        {"A", "male", 0, "z1.zon", "M0"},
        {"A-0", "female", -5, "z1.zon", "M1"},
        {"A-0", "male", -2, "z1.zon", "M2"},
    };
    const auto edgeGallery = TrophyRoomGallery::build(edgeTrophies);
    pp::require(edgeGallery.signs().size() == 3u &&
                    edgeGallery.findBySlot(0)->actorName == "Trophy-A-0" &&
                    edgeGallery.findBySlot(1)->actorName == "Trophy-A-0-1" &&
                    edgeGallery.findBySlot(2)->actorName == "Trophy-A-0-2",
                "hyphenated species names keep distinct Trophy- actor names");
    pp::require(edgeGallery.findBySlot(0)->isPersonalBestForSpecies &&
                    !edgeGallery.findBySlot(1)->isPersonalBestForSpecies &&
                    edgeGallery.findBySlot(2)->isPersonalBestForSpecies,
                "personal best handles zero and negative trophy weights");
    const auto* bestNeg = edgeGallery.heaviestForSpecies("A-0");
    pp::require(bestNeg != nullptr && bestNeg->trophy.weight == -2,
                "heaviestForSpecies picks least-negative weight");
    const auto edgeSorted = edgeGallery.sortedSigns(TrophySortOrder::WeightDescending);
    pp::require(edgeSorted.size() == 3u && edgeSorted[0]->trophy.weight == 0 &&
                    edgeSorted[1]->trophy.weight == -2 && edgeSorted[2]->trophy.weight == -5,
                "WeightDescending orders 0 > -2 > -5");

    const auto dinoAllVm = buildDinopediaView(dinos);
    const auto dinoCarnVm = buildDinopediaView(dinos, true);
    pp::require(dinoAllVm.rows.size() == 2u && dinoCarnVm.rows.size() == 1u &&
                    dinoCarnVm.rows[0].id == "AlphaRaptor",
                "dinopedia view model diet filter");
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
        const auto assetReport = validateStoreAssets(catalog, *dinoCat);
        pp::require(assetReport.catalogRecordCount == dinoCat->records.size(),
                    "store asset report catalog count matches");
        pp::require(assetReport.checks.size() == catalog.weapons.size() + catalog.equipment.size(),
                    "store asset report checks all store items");
        pp::require(assetReport.summaryLine().find("Store assets:") == 0u,
                    "store asset report summaryLine formatted");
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

    // Verify DinopediaCatalog against corpus Dinosaurs.sss.
    const auto dinos = DinopediaCatalog::buildFromSss(readWholeFile(sssRoot / "Dinosaurs.sss"));
    pp::require(dinos.cards().size() == 9u, "corpus dinopedia has 9 species");
    const auto* trex = dinos.find("TRex");
    pp::require(trex != nullptr && trex->isCarnivore && !trex->description.empty(),
                "corpus TRex dinopedia card");
    const auto* gastonia = dinos.find("Gastonia");
    pp::require(gastonia != nullptr && !gastonia->isCarnivore && gastonia->weightLbs.valid,
                "corpus Gastonia dinopedia card");
    const auto* quetz = dinos.find("Quetzalcoatlus");
    pp::require(quetz != nullptr && quetz->flightHeight > 0.0,
                "corpus Quetzalcoatlus flies");

    // Verify screen view-models against corpus data.
    const auto corpusContractVm = buildContractSelectView(flow, catalog, false);
    pp::require(corpusContractVm.rows.size() == catalog.contracts.size(),
                "corpus contract select view matches catalog");
    const auto corpusStoreVm = buildLoadoutStoreView(flow, catalog);
    pp::require(corpusStoreVm.rows.size() == catalog.weapons.size() + catalog.equipment.size(),
                "corpus loadout store view matches catalog");
    if (dinoCat) {
        const auto assetReport = validateStoreAssets(catalog, *dinoCat);
        pp::require(assetReport.okCount() + assetReport.missingCount() == assetReport.checks.size(),
                    "corpus store asset report ok+missing equals total checks");
        pp::require(assetReport.referencedItems <= assetReport.checks.size(),
                    "corpus store asset report referencedItems bounded by checks");
        pp::require(assetReport.find("Binoculars") != nullptr,
                    "corpus store asset report finds Binoculars");
        const auto diagStoreVm = buildLoadoutStoreView(flow, catalog, &assetReport);
        bool foundAssetSummary = false;
        const std::string expectedSummary = assetReport.summaryLine();
        for (const auto& line : diagStoreVm.summaryLines) {
            if (line == expectedSummary) {
                foundAssetSummary = true;
                break;
            }
        }
        pp::require(foundAssetSummary, "corpus loadout store view includes Store assets summary line");

        // Verify MenuController::setStoreAssetReport surfaces diagnostics via buildCurrentView().
        ScopedTempDir diagTmp("corpus_store_diag");
        const auto diagRoot = pp::profile::SandboxRoot::fromPath(diagTmp.dir);
        pp::profile::SandboxProfileStore diagStore(diagRoot);
        MenuController diagCtrl(diagStore, catalog, &dinos, false);
        pp::require(diagCtrl.createHunter("DiagHunter", true).ok, "corpus diag createHunter");
        pp::require(diagCtrl.dispatchAction("contracts").ok, "corpus diag to ContractSelect");
        pp::require(diagCtrl.dispatchAction("loadout").ok, "corpus diag to LoadoutStore");
        pp::require(diagCtrl.storeAssetReport() == nullptr, "corpus diag report starts null");

        diagCtrl.setStoreAssetReport(&assetReport);
        pp::require(diagCtrl.storeAssetReport() == &assetReport, "corpus diag report getter matches");
        const auto ctrlDiagVm = diagCtrl.buildCurrentView();
        bool ctrlHasSummary = false;
        for (const auto& line : ctrlDiagVm.summaryLines) {
            if (line == expectedSummary) {
                ctrlHasSummary = true;
                break;
            }
        }
        pp::require(ctrlHasSummary,
                    "MenuController::setStoreAssetReport surfaces summary line on LoadoutStore");
        pp::require(ctrlDiagVm.rows.size() == catalog.weapons.size() + catalog.equipment.size(),
                    "corpus diag LoadoutStore preserves all catalog rows");

        diagCtrl.setStoreAssetReport(nullptr);
        const auto ctrlNoDiagVm = diagCtrl.buildCurrentView();
        bool ctrlStillHasSummary = false;
        for (const auto& line : ctrlNoDiagVm.summaryLines) {
            if (line == expectedSummary) {
                ctrlStillHasSummary = true;
                break;
            }
        }
        pp::require(!ctrlStillHasSummary,
                    "clearing MenuController::setStoreAssetReport removes summary line");
    }
    const auto corpusDinoVm = buildDinopediaView(dinos);
    pp::require(corpusDinoVm.rows.size() == 9u, "corpus dinopedia view has 9 rows");

    // Verify Dinopedia diet filter counts partition all 9 corpus species.
    const auto corpusCarnVm = buildDinopediaView(dinos, true);
    const auto corpusHerbVm = buildDinopediaView(dinos, false);
    pp::require(corpusCarnVm.rows.size() > 0u && corpusHerbVm.rows.size() > 0u &&
                    corpusCarnVm.rows.size() + corpusHerbVm.rows.size() == 9u,
                "corpus dinopedia diet filters partition all 9 species");

    // Verify CareerSessionBridge::buildDescriptor across all corpus missions.
    std::size_t validCount = 0;
    std::size_t timeFormattedCount = 0;
    std::size_t trophyHuntCount = 0;
    for (const auto& c : catalog.contracts) {
        CareerFlow missionFlow;
        HunterProfileState hp;
        hp.name = "CorpusBridge";
        hp.credits = 5000;
        pp::require(missionFlow.selectProfile(hp).ok, "corpus bridge select profile");
        pp::require(missionFlow.transitionTo(ScreenId::ContractSelect).ok, "corpus bridge ContractSelect");
        pp::require(missionFlow.selectContract(catalog, c.objectName, false).ok, "corpus bridge select contract");
        pp::require(missionFlow.enterHuntBriefing().ok, "corpus bridge briefing");
        const auto desc = CareerSessionBridge::buildDescriptor(missionFlow);
        pp::require(desc.has_value(), "corpus bridge descriptor present");
        pp::require(desc->zoneName == c.mapName, "corpus bridge zoneName matches contract");
        pp::require(desc->rewardCredits == c.rewardCredits, "corpus bridge rewardCredits matches");
        pp::require(desc->isTrophyHunt == c.isTrophyHunt, "corpus bridge isTrophyHunt matches");
        if (desc->isValid()) {
            ++validCount;
        }
        if (desc->isTrophyHunt) {
            ++trophyHuntCount;
        }
        if (!desc->timeOfDay.empty()) {
            pp::require(desc->timeOfDay.size() == 5u && desc->timeOfDay[2] == ':',
                        "corpus bridge timeOfDay is zero-padded HH:MM");
            ++timeFormattedCount;
        }
    }
    pp::require(validCount == catalog.contracts.size(), "all corpus mission descriptors are valid");
    pp::require(timeFormattedCount > 0u, "corpus has missions with HH:MM timeOfDay");
    pp::require(trophyHuntCount > 0u, "corpus has trophy hunt missions");

    // End-to-end MenuController + ScreenFlowTrace smoke test against corpus scripts.
    ScopedTempDir corpusTmp("corpus_flow_trace");
    const auto corpusRoot = pp::profile::SandboxRoot::fromPath(corpusTmp.dir);
    pp::profile::SandboxProfileStore corpusStore(corpusRoot);
    ScreenFlowTrace corpusTrace;
    MenuController corpusCtrl(corpusStore, catalog, &dinos, true);
    corpusCtrl.setFlowTrace(&corpusTrace);

    pp::require(corpusCtrl.dispatchAction("profiles").ok &&
                    corpusCtrl.currentScreen() == ScreenId::ProfileSelect,
                "corpus trace: MainMenu -> ProfileSelect");
    pp::require(corpusCtrl.dispatchAction("create", "TraceHunter").ok,
                "corpus trace: create TraceHunter");
    pp::require(corpusCtrl.dispatchAction("continue").ok &&
                    corpusCtrl.currentScreen() == ScreenId::ContractSelect,
                "corpus trace: ProfileSelect -> ContractSelect");
    pp::require(corpusCtrl.dispatchAction("select_contract", "Mission11").ok,
                "corpus trace: select Mission11");
    pp::require(corpusCtrl.dispatchAction("loadout").ok &&
                    corpusCtrl.currentScreen() == ScreenId::LoadoutStore,
                "corpus trace: ContractSelect -> LoadoutStore");
    pp::require(corpusCtrl.purchaseItemAndSave(StoreItem::Kind::Equipment, "Binoculars", true).ok,
                "corpus trace: purchase & equip Binoculars");
    pp::require(corpusCtrl.dispatchAction("briefing").ok &&
                    corpusCtrl.currentScreen() == ScreenId::HuntBriefing,
                "corpus trace: LoadoutStore -> HuntBriefing");
    SettingsSnapshot corpusSettings;
    corpusSettings.lastHunter = "TraceHunter";
    corpusSettings.fov = 78;
    corpusSettings.autoReloadEnabled = false;
    corpusSettings.hudEnabled = false;
    corpusCtrl.saveSettings(corpusSettings);
    const auto corpusLaunch = corpusCtrl.buildLaunchDescriptor();
    pp::require(corpusLaunch.has_value() && corpusLaunch->isValid() &&
                    corpusLaunch->contractObjectName == "Mission11" &&
                    corpusLaunch->fov == 78 &&
                    !corpusLaunch->autoReloadEnabled &&
                    !corpusLaunch->hudEnabled &&
                    corpusLaunch->equippedEquipmentIds.size() == 1u &&
                    corpusLaunch->equippedEquipmentIds[0] == "Binoculars",
                "corpus trace: launch descriptor valid with settings and Binoculars");

    // Verify CareerSessionBridge::buildDescriptor directly against corpus Mission11
    // both with default settings (nullptr) and explicit SettingsSnapshot overrides.
    const auto corpusBriefingOpt = corpusCtrl.flow().currentBriefing();
    pp::require(corpusBriefingOpt.has_value(), "corpus bridge: active briefing present");
    const auto corpusDefaultDesc =
        CareerSessionBridge::buildDescriptor(*corpusBriefingOpt, m11, nullptr);
    pp::require(corpusDefaultDesc.isValid() &&
                    corpusDefaultDesc.contractObjectName == m11->objectName &&
                    corpusDefaultDesc.zoneName == m11->mapName &&
                    corpusDefaultDesc.fov == 90 &&
                    corpusDefaultDesc.autoReloadEnabled &&
                    corpusDefaultDesc.hudEnabled,
                "corpus bridge: nullptr settings apply defaults on Mission11");
    const auto corpusOverrideDesc =
        CareerSessionBridge::buildDescriptor(*corpusBriefingOpt, m11, &corpusSettings);
    pp::require(corpusOverrideDesc.isValid() &&
                    corpusOverrideDesc.contractObjectName == m11->objectName &&
                    corpusOverrideDesc.fov == 78 &&
                    !corpusOverrideDesc.autoReloadEnabled &&
                    !corpusOverrideDesc.hudEnabled &&
                    corpusOverrideDesc.equippedEquipmentIds == corpusLaunch->equippedEquipmentIds,
                "corpus bridge: explicit SettingsSnapshot overrides match MenuController::buildLaunchDescriptor");
    pp::require(corpusCtrl.dispatchAction("launch").ok &&
                    corpusCtrl.currentScreen() == ScreenId::Loading,
                "corpus trace: HuntBriefing -> Loading");
    pp::require(corpusCtrl.flow().transitionTo(ScreenId::InHunt).ok,
                "corpus trace: Loading -> InHunt");

    PostHuntOutcome corpusOutcome;
    corpusOutcome.succeeded = true;
    corpusOutcome.missionObjectName = "Mission11";
    corpusOutcome.prizeMoney = m11->rewardCredits;
    corpusOutcome.elapsedSeconds = 90;
    corpusOutcome.trophy = TrophyRecord{"Gastonia", "female", 2100, m11->mapName, m11->displayName};
    pp::require(corpusCtrl.completeHuntAndSave(corpusOutcome, true).ok &&
                    corpusCtrl.currentScreen() == ScreenId::PostHuntSummary,
                "corpus trace: completeHuntAndSave -> PostHuntSummary");
    pp::require(corpusCtrl.dispatchAction("trophy_room").ok &&
                    corpusCtrl.currentScreen() == ScreenId::TrophyRoom,
                "corpus trace: PostHuntSummary -> TrophyRoom");

    // Verify MenuController::inspectTrophyActor and TrophyRoomGallery sorting/filtering
    // with real corpus Missions.sss / Dinosaurs.sss names.
    const auto* m12 = catalog.findContract("Mission12");
    const std::string secondMap = (m12 != nullptr && !m12->mapName.empty()) ? m12->mapName : m11->mapName;
    const std::string secondMission = (m12 != nullptr && !m12->displayName.empty()) ? m12->displayName : m11->displayName;
    const auto corpusGastoniaCard = corpusCtrl.inspectTrophyActor("Trophy-Gastonia-0");
    pp::require(corpusGastoniaCard.has_value() && corpusGastoniaCard->isPersonalBest &&
                    corpusGastoniaCard->signAssetKey == "ssm:trophy_sign_gastonia" &&
                    corpusGastoniaCard->missionLabel == m11->displayName,
                "corpus inspectTrophyActor finds initial Gastonia trophy");
    const auto corpusGastoniaCaseInsensitive = corpusCtrl.inspectTrophyActor("trophy-gastonia-0");
    pp::require(corpusGastoniaCaseInsensitive.has_value() &&
                    corpusGastoniaCaseInsensitive->actorName == "Trophy-Gastonia-0",
                "corpus inspectTrophyActor is case-insensitive");
    pp::require(!corpusCtrl.inspectTrophyActor("Trophy-Missing-9").has_value(),
                "corpus inspectTrophyActor returns nullopt for unknown actor");

    // Complete a second corpus hunt (TRex) and a heavier Gastonia trophy in the sandbox.
    pp::require(corpusCtrl.flow().activeProfile().has_value(), "corpus active profile present");
    HunterProfileState expanded = *corpusCtrl.flow().activeProfile();
    expanded.trophies.push_back(TrophyRecord{trex->speciesName, "male", 9800, secondMap, secondMission});
    expanded.trophies.push_back(TrophyRecord{gastonia->speciesName, "male", 2650, m11->mapName, m11->displayName});
    pp::profile::saveProfileState(corpusStore, expanded);
    const auto reloadedExpanded = pp::profile::loadProfileState(corpusStore, "TraceHunter");
    pp::require(reloadedExpanded.has_value() && reloadedExpanded->trophies.size() == 3u,
                "corpus expanded trophies persisted");
    pp::require(corpusCtrl.flow().selectProfile(*reloadedExpanded).ok &&
                    corpusCtrl.flow().transitionTo(ScreenId::TrophyRoom).ok,
                "corpus reload expanded trophies -> TrophyRoom");

    pp::require(corpusCtrl.dispatchAction("sort_weight").ok, "corpus sort_weight");
    auto corpusTrophyVm = corpusCtrl.buildCurrentView();
    pp::require(corpusTrophyVm.rows.size() == 3u &&
                    corpusTrophyVm.rows[0].title == trex->speciesName &&
                    corpusTrophyVm.rows[0].value == "9800 lbs" &&
                    corpusTrophyVm.rows[1].value == "2650 lbs",
                "corpus sort_weight orders TRex then heavier Gastonia");

    pp::require(corpusCtrl.dispatchAction("sort_species").ok, "corpus sort_species");
    corpusTrophyVm = corpusCtrl.buildCurrentView();
    pp::require(corpusTrophyVm.rows.size() == 3u &&
                    corpusTrophyVm.rows[0].title == gastonia->speciesName &&
                    corpusTrophyVm.rows[2].title == trex->speciesName,
                "corpus sort_species orders Gastonia before TRex");

    pp::require(corpusCtrl.dispatchAction("filter_species", gastonia->speciesName).ok,
                "corpus filter_species Gastonia");
    corpusTrophyVm = corpusCtrl.buildCurrentView();
    pp::require(corpusTrophyVm.rows.size() == 2u && corpusTrophyVm.findAction("clear_filter")->enabled,
                "corpus filter_species narrows to 2 Gastonia trophies");

    pp::require(corpusCtrl.dispatchAction("clear_filter").ok, "corpus clear_filter");
    corpusTrophyVm = corpusCtrl.buildCurrentView();
    pp::require(corpusTrophyVm.rows.size() == 3u && !corpusTrophyVm.findAction("clear_filter")->enabled,
                "corpus clear_filter restores all 3 trophies");

    const auto corpusGallery = TrophyRoomGallery::build(expanded.trophies);
    const auto* heaviestGastonia = corpusGallery.heaviestForSpecies("gAsToNiA");
    pp::require(heaviestGastonia != nullptr && heaviestGastonia->trophy.weight == 2650 &&
                    heaviestGastonia->isPersonalBestForSpecies,
                "corpus heaviestForSpecies is case-insensitive and picks heaviest");
    const auto oldGastoniaCard = corpusCtrl.inspectTrophyActor("Trophy-Gastonia-0");
    const auto newGastoniaCard = corpusCtrl.inspectTrophyActor("Trophy-Gastonia-2");
    pp::require(oldGastoniaCard.has_value() && !oldGastoniaCard->isPersonalBest &&
                    newGastoniaCard.has_value() && newGastoniaCard->isPersonalBest,
                "corpus personal best shifts to heavier Gastonia");
    const std::string corpusExport =
        corpusGallery.exportInfoText(TrophySortOrder::WeightDescending, gastonia->speciesName);
    pp::require(corpusExport.find("2650 lbs") < corpusExport.find("2100 lbs") &&
                    corpusExport.find(trex->speciesName) == std::string::npos,
                "corpus exportInfoText respects weight sort and species filter");

    pp::require(corpusTrace.failureCount() == 0u, "corpus trace has zero failures");
    const std::string corpusTranscript = corpusTrace.formatTranscript();
    pp::require(corpusTranscript.find("mainmenu --[profiles]--> create_hunter [OK]") != std::string::npos,
                "corpus transcript has mainmenu -> create_hunter");
    pp::require(corpusTranscript.find("create_hunter --[continue]--> mission_select [OK]") != std::string::npos,
                "corpus transcript has create_hunter -> mission_select");
    pp::require(corpusTranscript.find("mission_select --[loadout]--> loadout_store [OK]") != std::string::npos,
                "corpus transcript has mission_select -> loadout_store");
    pp::require(corpusTranscript.find("loadout_store --[briefing]--> missionstartdialog [OK]") != std::string::npos,
                "corpus transcript has loadout_store -> missionstartdialog");
    pp::require(corpusTranscript.find("missionstartdialog --[save_settings(TraceHunter)]--> missionstartdialog [OK]") != std::string::npos,
                "corpus transcript has save_settings(TraceHunter) on missionstartdialog");
    pp::require(corpusTranscript.find("missionstartdialog --[launch]--> loading_screen [OK]") != std::string::npos,
                "corpus transcript has missionstartdialog -> loading_screen");
    pp::require(corpusTranscript.find("complete_hunt") != std::string::npos &&
                    corpusTranscript.find("missioncompletedialog --[trophy_room]--> trophy_gallery [OK]") != std::string::npos,
                "corpus transcript has complete_hunt -> trophy_gallery");

    const auto traceReloaded = pp::profile::loadProfileState(corpusStore, "TraceHunter");
    pp::require(traceReloaded.has_value() && traceReloaded->trophies.size() == 3u &&
                    traceReloaded->equippedEquipmentIds.count("Binoculars") == 1u,
                "corpus trace hunter persisted to sandbox");

    // Verify MenuController::buildCurrentView() across Dinopedia diet filter actions
    // and resetFilters() using real Dinosaurs.sss corpus data.
    MenuController dinoCtrl(corpusStore, catalog, &dinos, true);
    pp::require(dinoCtrl.dispatchAction("dinopedia").ok &&
                    dinoCtrl.currentScreen() == ScreenId::Dinopedia,
                "corpus dinopedia: MainMenu -> Dinopedia");
    auto dinoVm = dinoCtrl.buildCurrentView();
    pp::require(dinoVm.screenId == ScreenId::Dinopedia &&
                    dinoVm.rows.size() == 9u &&
                    dinoVm.findAction("filter_carnivore") != nullptr &&
                    dinoVm.findAction("filter_herbivore") != nullptr &&
                    dinoVm.findAction("clear_diet_filter") != nullptr &&
                    !dinoVm.findAction("clear_diet_filter")->enabled,
                "corpus dinopedia: initial unfiltered view lists all 9 species");

    pp::require(dinoCtrl.dispatchAction("filter_carnivore").ok,
                "corpus dinopedia: dispatch filter_carnivore");
    const auto carnVm = dinoCtrl.buildCurrentView();
    pp::require(carnVm.rows.size() > 0u && carnVm.rows.size() < 9u &&
                    carnVm.findAction("clear_diet_filter")->enabled,
                "corpus dinopedia: filter_carnivore narrows rows and enables clear_diet_filter");

    pp::require(dinoCtrl.dispatchAction("filter_herbivore").ok,
                "corpus dinopedia: dispatch filter_herbivore");
    const auto herbVm = dinoCtrl.buildCurrentView();
    pp::require(herbVm.rows.size() > 0u && herbVm.rows.size() < 9u &&
                    herbVm.rows.size() + carnVm.rows.size() == 9u &&
                    herbVm.findAction("clear_diet_filter")->enabled,
                "corpus dinopedia: filter_herbivore complements carnivores across all 9 species");

    pp::require(dinoCtrl.dispatchAction("clear_diet_filter").ok,
                "corpus dinopedia: dispatch clear_diet_filter");
    dinoVm = dinoCtrl.buildCurrentView();
    pp::require(dinoVm.rows.size() == 9u &&
                    !dinoVm.findAction("clear_diet_filter")->enabled,
                "corpus dinopedia: clear_diet_filter restores all 9 species");

    // Verify resetFilters() clears both Dinopedia diet filter and Trophy Room species filter.
    pp::require(dinoCtrl.dispatchAction("filter_carnivore").ok,
                "corpus dinopedia: re-apply filter_carnivore before resetFilters");
    dinoCtrl.setTrophySpeciesFilter(gastonia->speciesName);
    pp::require(dinoCtrl.dinopediaDietFilter().has_value() &&
                    !dinoCtrl.trophySpeciesFilter().empty(),
                "corpus dinopedia: both filters active before resetFilters");
    dinoCtrl.resetFilters();
    pp::require(!dinoCtrl.dinopediaDietFilter().has_value() &&
                    dinoCtrl.trophySpeciesFilter().empty(),
                "corpus dinopedia: resetFilters clears both filters");
    dinoVm = dinoCtrl.buildCurrentView();
    pp::require(dinoVm.rows.size() == 9u &&
                    !dinoVm.findAction("clear_diet_filter")->enabled,
                "corpus dinopedia: view restored to 9 species after resetFilters");

    // Verify CareerFlow::selectContract and MenuController::selectContract episode gating
    // across all corpus contracts at representative episode ranks.
    const EpisodeRank probeRanks[] = {{1, 1}, {1, 3}, {2, 2}, {4, 3}};
    for (const EpisodeRank& rank : probeRanks) {
        HunterProfileState gateHunter;
        gateHunter.name = "GateHunter";
        gateHunter.unlockedEpisode = rank;

        CareerFlow gateFlow;
        pp::require(gateFlow.selectProfile(gateHunter).ok, "corpus gate: selectProfile");
        pp::require(gateFlow.transitionTo(ScreenId::ContractSelect).ok,
                    "corpus gate: enter ContractSelect");

        MenuController gateCtrl(corpusStore, catalog, &dinos, true);
        pp::require(gateCtrl.flow().selectProfile(gateHunter).ok &&
                        gateCtrl.flow().transitionTo(ScreenId::ContractSelect).ok,
                    "corpus gate: controller enter ContractSelect");

        const auto avail = gateFlow.availableContracts(catalog, true);
        std::size_t expectedAvail = 0;
        for (const auto& c : catalog.contracts) {
            const bool shouldUnlock = rank.meets(c.requiredBaseEpisode, c.requiredSubEpisode);
            if (shouldUnlock) {
                ++expectedAvail;
            }
            const auto flowRes = gateFlow.selectContract(catalog, c.objectName, true);
            const auto ctrlRes = gateCtrl.selectContract(c.objectName);
            pp::require(flowRes.ok == shouldUnlock,
                        "corpus gate: CareerFlow::selectContract matches Missions.sss episode rank");
            pp::require(ctrlRes.ok == shouldUnlock,
                        "corpus gate: MenuController::selectContract matches Missions.sss episode rank");
        }
        pp::require(avail.size() == expectedAvail,
                    "corpus gate: availableContracts count matches unlocked Missions.sss contracts");
    }

    // Verify MenuController::completeHuntAndSave() round-trips a multi-trophy career
    // (win with trophy + episode unlock + ep*.dat, duplicate mission win, loss without
    // trophy, loss with trophy, and shrink/reload pruning stale trophy_<i> entries).
    {
        ScopedTempDir careerTmp("corpus_career_roundtrip");
        const auto careerRoot = pp::profile::SandboxRoot::fromPath(careerTmp.dir);
        pp::profile::SandboxProfileStore careerStore(careerRoot);
        MenuController careerCtrl(careerStore, catalog, &dinos, true);

        pp::require(careerCtrl.createHunter("CareerHunter", true).ok,
                    "corpus career: create CareerHunter");
        const std::int64_t startCredits = careerCtrl.flow().activeProfile()->credits;

        auto runHunt = [&](std::string_view missionId, PostHuntOutcome outcome, bool unlockNext) {
            pp::require(careerCtrl.flow().transitionTo(ScreenId::ContractSelect).ok ||
                            careerCtrl.flow().currentScreen() == ScreenId::ContractSelect,
                        "corpus career: enter ContractSelect");
            pp::require(careerCtrl.selectContract(missionId).ok,
                        "corpus career: select contract");
            pp::require(careerCtrl.flow().enterHuntBriefing().ok,
                        "corpus career: enter HuntBriefing");
            pp::require(careerCtrl.flow().transitionTo(ScreenId::Loading).ok,
                        "corpus career: enter Loading");
            pp::require(careerCtrl.flow().transitionTo(ScreenId::InHunt).ok,
                        "corpus career: enter InHunt");
            pp::require(careerCtrl.completeHuntAndSave(std::move(outcome), unlockNext).ok,
                        "corpus career: completeHuntAndSave");
            pp::require(careerCtrl.currentScreen() == ScreenId::PostHuntSummary,
                        "corpus career: landed on PostHuntSummary");
        };

        // 1) Win Mission11 with Gastonia trophy -> unlocks 1.2 and writes ep12.dat.
        PostHuntOutcome win1;
        win1.succeeded = true;
        win1.missionObjectName = m11->objectName;
        win1.prizeMoney = m11->rewardCredits;
        win1.elapsedSeconds = 80;
        win1.trophy = TrophyRecord{gastonia->speciesName, "female", 2050, m11->mapName, m11->displayName};
        runHunt(m11->objectName, win1, true);

        // 2) Lose Mission11 with zero prize and empty-species trophy -> ignored trophy, no credit gain.
        PostHuntOutcome loseEmptyTrophy;
        loseEmptyTrophy.succeeded = false;
        loseEmptyTrophy.missionObjectName = m11->objectName;
        loseEmptyTrophy.prizeMoney = 999;
        loseEmptyTrophy.elapsedSeconds = 35;
        loseEmptyTrophy.trophy = TrophyRecord{"", "male", 100, m11->mapName, m11->displayName};
        runHunt(m11->objectName, loseEmptyTrophy, true);

        // 3) Re-win Mission11 (duplicate completion) with TRex trophy -> unlocks 1.3 and writes ep13.dat.
        PostHuntOutcome win2;
        win2.succeeded = true;
        win2.missionObjectName = m11->objectName;
        win2.prizeMoney = m11->rewardCredits;
        win2.elapsedSeconds = 110;
        win2.trophy = TrophyRecord{trex->speciesName, "male", 9400, secondMap, secondMission};
        runHunt(m11->objectName, win2, true);

        // Reload and verify persistence across DinoPrefs.txt, trophies.txt, and ep13.dat.
        const auto loaded = pp::profile::loadProfileState(careerStore, "CareerHunter");
        pp::require(loaded.has_value(), "corpus career: reload CareerHunter");
        pp::require(loaded->unlockedEpisode == EpisodeRank{1, 3},
                    "corpus career: unlocked episode advanced to 1.3");
        pp::require(careerStore.loadEpisodeMarker("CareerHunter", 1, 2).has_value() &&
                        careerStore.loadEpisodeMarker("CareerHunter", 1, 3).has_value(),
                    "corpus career: ep12.dat and ep13.dat persisted");
        pp::require(loaded->completedMissions.size() == 1u &&
                        loaded->completedMissions.count(m11->objectName) == 1u,
                    "corpus career: duplicate mission completion stays deduplicated");
        pp::require(loaded->credits == startCredits + 2LL * m11->rewardCredits,
                    "corpus career: failed hunt prize ignored and two wins summed");
        pp::require(loaded->trophies.size() == 2u &&
                        loaded->trophies[0].species == gastonia->speciesName &&
                        loaded->trophies[1].species == trex->speciesName,
                    "corpus career: empty-species trophy skipped and 2 valid trophies persisted");
        pp::require(careerStore.loadTrophies("CareerHunter").has_value(),
                    "corpus career: trophies.txt written");

        // 4) Shrink trophies from 2 -> 1, save, and verify stale trophy_1 is pruned.
        HunterProfileState shrunk = *loaded;
        shrunk.trophies.resize(1u);
        pp::profile::saveProfileState(careerStore, shrunk, true);
        const auto shrunkPrefs = careerStore.loadDinoPrefs("CareerHunter");
        pp::require(shrunkPrefs.has_value() &&
                        pp::profile::getLastSetValue(*shrunkPrefs, "trophy_0").has_value() &&
                        !pp::profile::getLastSetValue(*shrunkPrefs, "trophy_1").has_value(),
                    "corpus career: shrinking trophies prunes stale trophy_1");
        const auto shrunkReload = pp::profile::loadProfileState(careerStore, "CareerHunter");
        pp::require(shrunkReload.has_value() && shrunkReload->trophies.size() == 1u &&
                        shrunkReload->trophies[0].species == gastonia->speciesName,
                    "corpus career: shrunk trophy list reloads cleanly");
    }

    // Verify MenuController store round-trip against real Projectiles.sss / Equip.sss / Dino.cat:
    // credit deduction, episode gating, insufficient credits, duplicate rejection,
    // DinoPrefs.txt persistence, equip/unequip persistence, and StoreAssetReport diagnostics.
    {
        ScopedTempDir storeTmp("corpus_store_roundtrip");
        const auto storeRoot = pp::profile::SandboxRoot::fromPath(storeTmp.dir);
        pp::profile::SandboxProfileStore storeSave(storeRoot);
        MenuController storeCtrl(storeSave, catalog, &dinos, true);

        std::unique_ptr<StoreAssetReport> storeReport;
        if (dinoCat) {
            storeReport = std::make_unique<StoreAssetReport>(validateStoreAssets(catalog, *dinoCat));
            storeCtrl.setStoreAssetReport(storeReport.get());
        }

        const StoreItem* ep1Weapon = nullptr;
        const StoreItem* gatedWeapon = nullptr;
        for (const auto& w : catalog.weapons) {
            if (!ep1Weapon && w.baseEpisode == 1 && w.subEpisode == 1 && w.price > 0) {
                ep1Weapon = &w;
            }
            if (!gatedWeapon && (w.baseEpisode > 1 || w.subEpisode > 1) && w.price > 0) {
                gatedWeapon = &w;
            }
        }
        const StoreItem* ep1Equip = nullptr;
        for (const auto& e : catalog.equipment) {
            if (!ep1Equip && e.baseEpisode == 1 && e.subEpisode == 1 && e.price > 0) {
                ep1Equip = &e;
            }
        }
        pp::require(ep1Weapon != nullptr && ep1Equip != nullptr,
                    "corpus store: found ep 1.1 weapon and equipment items");

        HunterProfileState shopper;
        shopper.name = "StoreHunter";
        shopper.unlockedEpisode = {1, 1};
        shopper.credits = static_cast<std::int64_t>(ep1Weapon->price) +
                          static_cast<std::int64_t>(ep1Equip->price) + 100LL;
        pp::profile::saveProfileState(storeSave, shopper, true);
        pp::require(storeCtrl.selectHunter("StoreHunter").ok, "corpus store: select StoreHunter");
        pp::require(storeCtrl.dispatchAction("contracts").ok &&
                        storeCtrl.dispatchAction("loadout").ok &&
                        storeCtrl.currentScreen() == ScreenId::LoadoutStore,
                    "corpus store: navigate to LoadoutStore");

        if (storeReport) {
            const auto vm = storeCtrl.buildCurrentView();
            const std::string expected = storeReport->summaryLine();
            bool found = false;
            for (const auto& line : vm.summaryLines) {
                if (line == expected) {
                    found = true;
                    break;
                }
            }
            pp::require(found, "corpus store: LoadoutStore surfaces StoreAssetReport summary");
        }

        // Gated weapon must be rejected at episode 1.1 even if player has enough credits.
        if (gatedWeapon != nullptr) {
            shopper.credits = std::max(shopper.credits, static_cast<std::int64_t>(gatedWeapon->price) + 500LL);
            pp::profile::saveProfileState(storeSave, shopper, true);
            pp::require(storeCtrl.selectHunter("StoreHunter").ok, "corpus store: reload funded StoreHunter");
            const std::int64_t beforeGate = storeCtrl.flow().activeProfile()->credits;
            pp::require(!storeCtrl.purchaseItemAndSave(StoreItem::Kind::Weapon, gatedWeapon->id, false).ok,
                        "corpus store: episode gate rejects locked weapon");
            pp::require(storeCtrl.flow().activeProfile()->credits == beforeGate,
                        "corpus store: rejected gated purchase leaves credits unchanged");
        }

        // Purchase ep 1.1 weapon and equipment, verifying exact credit deduction,
        // idempotent re-purchase (no double-charge), and auto-equip.
        const std::int64_t beforeBuy = storeCtrl.flow().activeProfile()->credits;
        pp::require(storeCtrl.purchaseItemAndSave(StoreItem::Kind::Weapon, ep1Weapon->id, true).ok,
                    "corpus store: purchase ep 1.1 weapon");
        pp::require(storeCtrl.purchaseItemAndSave(StoreItem::Kind::Weapon, ep1Weapon->id, true).ok &&
                        storeCtrl.flow().activeProfile()->credits ==
                            beforeBuy - static_cast<std::int64_t>(ep1Weapon->price),
                    "corpus store: duplicate weapon purchase is idempotent without double-charging");
        pp::require(storeCtrl.purchaseItemAndSave(StoreItem::Kind::Equipment, ep1Equip->id, true).ok,
                    "corpus store: purchase ep 1.1 equipment");
        const std::int64_t expectedAfterBuy =
            beforeBuy - static_cast<std::int64_t>(ep1Weapon->price) -
            static_cast<std::int64_t>(ep1Equip->price);
        pp::require(storeCtrl.flow().activeProfile()->credits == expectedAfterBuy,
                    "corpus store: credits deducted accurately");

        // Verify DinoPrefs.txt round-trip preserves credits, owned sets, and equipped state.
        const auto reloadedStore = pp::profile::loadProfileState(storeSave, "StoreHunter");
        pp::require(reloadedStore.has_value() &&
                        reloadedStore->credits == expectedAfterBuy &&
                        reloadedStore->ownedWeapons.count(ep1Weapon->id) == 1u &&
                        reloadedStore->equippedWeaponId == ep1Weapon->id &&
                        reloadedStore->ownedEquipment.count(ep1Equip->id) == 1u &&
                        reloadedStore->equippedEquipmentIds.count(ep1Equip->id) == 1u,
                    "corpus store: purchases & equip persisted in DinoPrefs.txt");

        // Unequip equipment and verify persistence.
        pp::require(storeCtrl.equipEquipmentAndSave(ep1Equip->id, false).ok,
                    "corpus store: unequip equipment");
        const auto reloadedUnequip = pp::profile::loadProfileState(storeSave, "StoreHunter");
        pp::require(reloadedUnequip.has_value() &&
                        reloadedUnequip->ownedEquipment.count(ep1Equip->id) == 1u &&
                        reloadedUnequip->equippedEquipmentIds.count(ep1Equip->id) == 0u,
                    "corpus store: unequip persisted while ownership retained");

        // Unlock episode 4.3 and verify gated weapon can now be purchased and persisted.
        if (gatedWeapon != nullptr) {
            HunterProfileState unlocked = *reloadedUnequip;
            unlocked.unlockedEpisode = {4, 3};
            unlocked.credits = static_cast<std::int64_t>(gatedWeapon->price);
            pp::profile::saveProfileState(storeSave, unlocked, true);
            pp::require(storeCtrl.selectHunter("StoreHunter").ok,
                        "corpus store: reload unlocked StoreHunter");
            pp::require(storeCtrl.purchaseItemAndSave(StoreItem::Kind::Weapon, gatedWeapon->id, true).ok,
                        "corpus store: gated weapon purchasable once episode unlocked");
            const auto reloadedGated = pp::profile::loadProfileState(storeSave, "StoreHunter");
            pp::require(reloadedGated.has_value() &&
                            reloadedGated->credits == 0 &&
                            reloadedGated->ownedWeapons.count(gatedWeapon->id) == 1u &&
                            reloadedGated->equippedWeaponId == gatedWeapon->id,
                        "corpus store: gated weapon purchase persisted with zero remaining credits");
        }
    }

    // Verify corpus-backed MenuController delete-hunter confirmation & loadLastHunter() round-trip,
    // including preserving non-last_hunter config.cfg cvars when the active hunter is deleted.
    {
        ScopedTempDir delTmp("corpus_delete_last_hunter");
        const auto delRoot = pp::profile::SandboxRoot::fromPath(delTmp.dir);
        pp::profile::SandboxProfileStore delStore(delRoot);
        MenuController delCtrl(delStore, catalog, &dinos, true);

        SettingsSnapshot customSettings;
        customSettings.hudEnabled = false;
        customSettings.ammoStringEnabled = false;
        customSettings.hudDepth = 7;
        customSettings.showWindEnabled = false;
        customSettings.scopeIndex = 3;
        customSettings.fov = 82;
        customSettings.autoReloadEnabled = false;
        delCtrl.saveSettings(customSettings);

        pp::require(delCtrl.dispatchAction("profiles").ok &&
                        delCtrl.currentScreen() == ScreenId::ProfileSelect,
                    "corpus delete: navigate to ProfileSelect");
        pp::require(delCtrl.dispatchAction("create", "KeepHunter").ok,
                    "corpus delete: create KeepHunter");
        pp::require(delCtrl.dispatchAction("create", "DeleteMe").ok,
                    "corpus delete: create DeleteMe");
        pp::require(delStore.loadConfig().lastHunter() == "DeleteMe",
                    "corpus delete: last_hunter set to DeleteMe");

        // Cancel delete must preserve both DeleteMe and last_hunter.
        pp::require(delCtrl.dispatchAction("delete", "DeleteMe").ok &&
                        delCtrl.isConfirmingDeleteHunter(),
                    "corpus delete: request delete confirmation");
        pp::require(delCtrl.dispatchAction("cancel_delete").ok &&
                        !delCtrl.isConfirmingDeleteHunter(),
                    "corpus delete: cancel delete confirmation");
        pp::require(delStore.listProfiles().size() == 2u &&
                        delStore.loadConfig().lastHunter() == "DeleteMe",
                    "corpus delete: cancel keeps DeleteMe and last_hunter");

        // Confirm delete clears activeProfile and last_hunter while preserving other cvars.
        pp::require(delCtrl.dispatchAction("delete", "DeleteMe").ok &&
                        delCtrl.dispatchAction("confirm_delete").ok &&
                        !delCtrl.isConfirmingDeleteHunter(),
                    "corpus delete: confirm delete DeleteMe");
        pp::require(!delCtrl.flow().activeProfile().has_value(),
                    "corpus delete: activeProfile cleared on active deletion");
        pp::require(delStore.listProfiles().size() == 1u &&
                        delStore.listProfiles()[0] == "KeepHunter",
                    "corpus delete: only KeepHunter remains");

        const SettingsSnapshot afterDelete = delCtrl.loadSettings();
        pp::require(afterDelete.lastHunter.empty() &&
                        !afterDelete.hudEnabled &&
                        !afterDelete.ammoStringEnabled &&
                        afterDelete.hudDepth == 7 &&
                        !afterDelete.showWindEnabled &&
                        afterDelete.scopeIndex == 3 &&
                        afterDelete.fov == 82 &&
                        !afterDelete.autoReloadEnabled,
                    "corpus delete: clearing last_hunter preserves all other config.cfg cvars");

        // Fresh controller sees no last_hunter, then loads KeepHunter after selection.
        MenuController reloadCtrl(delStore, catalog, &dinos, true);
        pp::require(!reloadCtrl.loadLastHunter(),
                    "corpus delete: loadLastHunter returns false after deletion");
        pp::require(reloadCtrl.selectHunter("KeepHunter").ok,
                    "corpus delete: select KeepHunter");
        MenuController secondReloadCtrl(delStore, catalog, &dinos, true);
        pp::require(secondReloadCtrl.loadLastHunter() &&
                        secondReloadCtrl.flow().activeProfile().has_value() &&
                        secondReloadCtrl.flow().activeProfile()->name == "KeepHunter",
                    "corpus delete: loadLastHunter restores KeepHunter");
    }

    // Verify corpus-backed MenuController Dinopedia diet-filter + ScreenFlowTrace transcript
    // exercising real Dinosaurs.sss records.
    {
        ScopedTempDir traceTmp("corpus_dinopedia_trace");
        const auto traceRoot = pp::profile::SandboxRoot::fromPath(traceTmp.dir);
        pp::profile::SandboxProfileStore traceStore(traceRoot);
        ScreenFlowTrace dinoTrace;
        MenuController traceCtrl(traceStore, catalog, &dinos, true);
        traceCtrl.setFlowTrace(&dinoTrace);

        pp::require(traceCtrl.dispatchAction("dinopedia").ok &&
                        traceCtrl.currentScreen() == ScreenId::Dinopedia,
                    "corpus dino trace: MainMenu -> Dinopedia");
        const auto allCount = traceCtrl.buildCurrentView().rows.size();
        pp::require(allCount == 9u, "corpus dino trace: all 9 species visible");

        pp::require(traceCtrl.dispatchAction("filter_carnivore").ok,
                    "corpus dino trace: filter_carnivore");
        const auto carnCount = traceCtrl.buildCurrentView().rows.size();
        pp::require(traceCtrl.dispatchAction("filter_herbivore").ok,
                    "corpus dino trace: filter_herbivore");
        const auto herbCount = traceCtrl.buildCurrentView().rows.size();
        pp::require(carnCount > 0u && herbCount > 0u && carnCount + herbCount == allCount,
                    "corpus dino trace: carnivore + herbivore counts partition all 9 species");

        pp::require(traceCtrl.dispatchAction("clear_diet_filter").ok,
                    "corpus dino trace: clear_diet_filter");
        pp::require(traceCtrl.buildCurrentView().rows.size() == allCount,
                    "corpus dino trace: clear_diet_filter restores all 9 species");

        pp::require(traceCtrl.dispatchAction("filter_carnivore").ok,
                    "corpus dino trace: re-apply filter_carnivore");
        traceCtrl.resetFilters();
        pp::require(traceCtrl.buildCurrentView().rows.size() == allCount,
                    "corpus dino trace: resetFilters restores all 9 species");
        pp::require(traceCtrl.dispatchAction("main_menu").ok &&
                        traceCtrl.currentScreen() == ScreenId::MainMenu,
                    "corpus dino trace: Dinopedia -> MainMenu");

        pp::require(dinoTrace.size() == 7u && dinoTrace.failureCount() == 0u,
                    "corpus dino trace: 7 entries recorded with 0 failures");
        const std::string transcript = dinoTrace.formatTranscript();
        pp::require(transcript.find("0: mainmenu --[dinopedia]--> dinopedia_screen [OK]") != std::string::npos &&
                        transcript.find("1: dinopedia_screen --[filter_carnivore]--> dinopedia_screen [OK]") != std::string::npos &&
                        transcript.find("2: dinopedia_screen --[filter_herbivore]--> dinopedia_screen [OK]") != std::string::npos &&
                        transcript.find("3: dinopedia_screen --[clear_diet_filter]--> dinopedia_screen [OK]") != std::string::npos &&
                        transcript.find("4: dinopedia_screen --[filter_carnivore]--> dinopedia_screen [OK]") != std::string::npos &&
                        transcript.find("5: dinopedia_screen --[reset_filters]--> dinopedia_screen [OK]") != std::string::npos &&
                        transcript.find("6: dinopedia_screen --[main_menu]--> mainmenu [OK]") != std::string::npos,
                    "corpus dino trace: transcript matches exact sequence");
    }

    // Verify corpus-backed MenuController full career + Trophy Room exportInfoText + ScreenFlowTrace
    // integration exercising completeHuntAndSave followed by sorting/filtering and transcript checks.
    {
        ScopedTempDir careerTmp("corpus_career_trophy_trace");
        const auto careerRoot = pp::profile::SandboxRoot::fromPath(careerTmp.dir);
        pp::profile::SandboxProfileStore careerStore(careerRoot);
        ScreenFlowTrace careerTrace;
        MenuController ctrl(careerStore, catalog, &dinos, true);
        ctrl.setFlowTrace(&careerTrace);

        pp::require(ctrl.createHunter("TrophyHunter", true).ok,
                    "corpus career trophy: createHunter");
        pp::require(ctrl.dispatchAction("contracts").ok &&
                        ctrl.currentScreen() == ScreenId::ContractSelect,
                    "corpus career trophy: enter ContractSelect");
        pp::require(!catalog.contracts.empty(), "corpus career trophy: catalog has contracts");
        const std::string firstContract = catalog.contracts.front().objectName;
        pp::require(ctrl.selectContract(firstContract).ok &&
                        ctrl.currentScreen() == ScreenId::ContractSelect,
                    "corpus career trophy: select first contract");
        pp::require(ctrl.dispatchAction("briefing").ok &&
                        ctrl.currentScreen() == ScreenId::HuntBriefing,
                    "corpus career trophy: enter HuntBriefing");
        pp::require(ctrl.dispatchAction("launch").ok &&
                        ctrl.currentScreen() == ScreenId::Loading,
                    "corpus career trophy: launch");
        pp::require(ctrl.flow().transitionTo(ScreenId::InHunt).ok &&
                        ctrl.currentScreen() == ScreenId::InHunt,
                    "corpus career trophy: enter InHunt #1");

        PostHuntOutcome outcome1;
        outcome1.succeeded = true;
        outcome1.missionObjectName = firstContract;
        outcome1.prizeMoney = 200;
        outcome1.notes = "First corpus hunt";
        outcome1.trophy = TrophyRecord{"Gastonia", "male", 1800, "cretaceous13.zon", firstContract};
        pp::require(ctrl.completeHuntAndSave(outcome1).ok &&
                        ctrl.currentScreen() == ScreenId::PostHuntSummary,
                    "corpus career trophy: completeHuntAndSave #1");

        // Run a second hunt to award a heavier TRex trophy.
        pp::require(ctrl.dispatchAction("contracts").ok &&
                        ctrl.currentScreen() == ScreenId::ContractSelect,
                    "corpus career trophy: re-enter ContractSelect");
        pp::require(ctrl.selectContract(firstContract).ok &&
                        ctrl.dispatchAction("briefing").ok &&
                        ctrl.dispatchAction("launch").ok &&
                        ctrl.flow().transitionTo(ScreenId::InHunt).ok &&
                        ctrl.currentScreen() == ScreenId::InHunt,
                    "corpus career trophy: launch second hunt");
        PostHuntOutcome outcome2;
        outcome2.succeeded = true;
        outcome2.missionObjectName = firstContract;
        outcome2.prizeMoney = 350;
        outcome2.notes = "Second corpus hunt";
        outcome2.trophy = TrophyRecord{"TRex", "female", 6200, "cretaceous13.zon", firstContract};
        pp::require(ctrl.completeHuntAndSave(outcome2).ok &&
                        ctrl.currentScreen() == ScreenId::PostHuntSummary,
                    "corpus career trophy: completeHuntAndSave #2");

        pp::require(ctrl.dispatchAction("trophy_room").ok &&
                        ctrl.currentScreen() == ScreenId::TrophyRoom,
                    "corpus career trophy: enter TrophyRoom");
        pp::require(ctrl.dispatchAction("sort_weight").ok,
                    "corpus career trophy: sort_weight");
        const ScreenViewModel weightVm = ctrl.buildCurrentView();
        pp::require(weightVm.rows.size() == 2u &&
                        weightVm.rows[0].title.find("TRex") != std::string::npos &&
                        weightVm.rows[1].title.find("Gastonia") != std::string::npos,
                    "corpus career trophy: weight descending orders TRex before Gastonia");

        pp::require(ctrl.dispatchAction("filter_species", "Gastonia").ok,
                    "corpus career trophy: filter_species Gastonia");
        const ScreenViewModel filteredVm = ctrl.buildCurrentView();
        pp::require(filteredVm.rows.size() == 1u &&
                        filteredVm.rows[0].title.find("Gastonia") != std::string::npos,
                    "corpus career trophy: species filter narrows to Gastonia");

        const auto gallery = TrophyRoomGallery::build(ctrl.flow().activeProfile()->trophies);
        const std::string exported = gallery.exportInfoText(TrophySortOrder::WeightDescending);
        pp::require(exported.find("TRex") != std::string::npos &&
                        exported.find("6200") != std::string::npos &&
                        exported.find("Gastonia") != std::string::npos &&
                        exported.find("1800") != std::string::npos,
                    "corpus career trophy: exportInfoText includes awarded trophies");

        pp::require(ctrl.dispatchAction("clear_filter").ok &&
                        ctrl.buildCurrentView().rows.size() == 2u,
                    "corpus career trophy: clear_filter restores both trophies");

        pp::require(careerTrace.size() == 15u && careerTrace.failureCount() == 0u,
                    "corpus career trophy: 15 trace entries with 0 failures");
        const std::string transcript = careerTrace.formatTranscript();
        pp::require(transcript.find("0: mainmenu --[create(TrophyHunter)]--> mainmenu [OK]") != std::string::npos &&
                        transcript.find("1: mainmenu --[contracts]--> mission_select [OK]") != std::string::npos &&
                        transcript.find("2: mission_select --[select_contract(" + firstContract + ")]--> mission_select [OK]") != std::string::npos &&
                        transcript.find("3: mission_select --[briefing]--> missionstartdialog [OK]") != std::string::npos &&
                        transcript.find("4: missionstartdialog --[launch]--> loading_screen [OK]") != std::string::npos &&
                        transcript.find("5: in_hunt --[complete_hunt(" + firstContract + ")]--> missioncompletedialog [OK]") != std::string::npos &&
                        transcript.find("6: missioncompletedialog --[contracts]--> mission_select [OK]") != std::string::npos &&
                        transcript.find("7: mission_select --[select_contract(" + firstContract + ")]--> mission_select [OK]") != std::string::npos &&
                        transcript.find("8: mission_select --[briefing]--> missionstartdialog [OK]") != std::string::npos &&
                        transcript.find("9: missionstartdialog --[launch]--> loading_screen [OK]") != std::string::npos &&
                        transcript.find("10: in_hunt --[complete_hunt(" + firstContract + ")]--> missioncompletedialog [OK]") != std::string::npos &&
                        transcript.find("11: missioncompletedialog --[trophy_room]--> trophy_gallery [OK]") != std::string::npos &&
                        transcript.find("12: trophy_gallery --[sort_weight]--> trophy_gallery [OK]") != std::string::npos &&
                        transcript.find("13: trophy_gallery --[filter_species(Gastonia)]--> trophy_gallery [OK]") != std::string::npos &&
                        transcript.find("14: trophy_gallery --[clear_filter]--> trophy_gallery [OK]") != std::string::npos,
                    "corpus career trophy: transcript matches exact career+trophy sequence");
    }

    // Corpus-backed multi-hunter save/load isolation test: verify two hunters'
    // trophies, credits, equipment, completed missions, and episode unlocks remain
    // strictly separated across SandboxProfileStore reloads and loadLastHunterProfile.
    {
        ScopedTempDir isoTmp("corpus_multi_hunter_isolation");
        const auto isoRoot = pp::profile::SandboxRoot::fromPath(isoTmp.dir);
        pp::profile::SandboxProfileStore isoStore(isoRoot);
        MenuController isoCtrl(isoStore, catalog, &dinos, true);

        const std::string missionId = m11->objectName;
        const std::int32_t missionReward = m11->rewardCredits;

        // HunterAlpha: buys/equips Binoculars, wins Mission11 with Gastonia trophy, unlocks ep 1.2.
        pp::require(isoCtrl.createHunter("HunterAlpha", true).ok,
                    "corpus iso: create HunterAlpha");
        const std::int64_t alphaStartCredits = isoCtrl.flow().activeProfile()->credits;
        pp::require(isoCtrl.dispatchAction("contracts").ok &&
                        isoCtrl.selectContract(missionId).ok &&
                        isoCtrl.dispatchAction("loadout").ok,
                    "corpus iso: HunterAlpha enters LoadoutStore");
        std::int64_t binoPrice = 0;
        if (const auto* bino = catalog.findEquipment("Binoculars")) {
            binoPrice = bino->price;
            pp::require(isoCtrl.purchaseItemAndSave(StoreItem::Kind::Equipment, "Binoculars", true).ok,
                        "corpus iso: HunterAlpha purchases Binoculars");
        }
        pp::require(isoCtrl.dispatchAction("briefing").ok &&
                        isoCtrl.dispatchAction("launch").ok &&
                        isoCtrl.flow().transitionTo(ScreenId::InHunt).ok,
                    "corpus iso: HunterAlpha launches hunt");
        PostHuntOutcome alphaWin;
        alphaWin.succeeded = true;
        alphaWin.missionObjectName = missionId;
        alphaWin.prizeMoney = missionReward;
        alphaWin.elapsedSeconds = 60;
        alphaWin.trophy = TrophyRecord{gastonia->speciesName, "female", 1950, m11->mapName, m11->displayName};
        pp::require(isoCtrl.completeHuntAndSave(alphaWin, true).ok,
                    "corpus iso: HunterAlpha completes hunt and saves");
        pp::require(isoCtrl.dispatchAction("main_menu").ok,
                    "corpus iso: HunterAlpha returns to MainMenu");

        // HunterBravo: fresh profile, no Binoculars, wins Mission11 with TRex trophy, stays at ep 1.1.
        pp::require(isoCtrl.createHunter("HunterBravo", true).ok,
                    "corpus iso: create HunterBravo");
        const std::int64_t bravoStartCredits = isoCtrl.flow().activeProfile()->credits;
        pp::require(isoCtrl.flow().activeProfile()->trophies.empty() &&
                        isoCtrl.flow().activeProfile()->equippedEquipmentIds.empty() &&
                        isoCtrl.flow().activeProfile()->unlockedEpisode == EpisodeRank{1, 1},
                    "corpus iso: HunterBravo starts clean without HunterAlpha state");
        pp::require(isoCtrl.dispatchAction("contracts").ok &&
                        isoCtrl.selectContract(missionId).ok &&
                        isoCtrl.dispatchAction("briefing").ok &&
                        isoCtrl.dispatchAction("launch").ok &&
                        isoCtrl.flow().transitionTo(ScreenId::InHunt).ok,
                    "corpus iso: HunterBravo launches hunt");
        PostHuntOutcome bravoWin;
        bravoWin.succeeded = true;
        bravoWin.missionObjectName = missionId;
        bravoWin.prizeMoney = missionReward + 250;
        bravoWin.elapsedSeconds = 105;
        bravoWin.trophy = TrophyRecord{trex->speciesName, "male", 8800, secondMap, secondMission};
        pp::require(isoCtrl.completeHuntAndSave(bravoWin, false).ok,
                    "corpus iso: HunterBravo completes hunt without advancing episode");

        // Reload via loadLastHunterProfile -> must be HunterBravo.
        const auto lastLoaded = pp::profile::loadLastHunterProfile(isoStore);
        pp::require(lastLoaded.has_value() && lastLoaded->name == "HunterBravo" &&
                        lastLoaded->credits == bravoStartCredits + missionReward + 250 &&
                        lastLoaded->unlockedEpisode == EpisodeRank{1, 1} &&
                        lastLoaded->equippedEquipmentIds.empty() &&
                        lastLoaded->trophies.size() == 1u &&
                        lastLoaded->trophies[0].species == trex->speciesName &&
                        lastLoaded->trophies[0].weight == 8800,
                    "corpus iso: loadLastHunterProfile returns isolated HunterBravo");

        // Reload HunterAlpha explicitly -> must retain ep 1.2, Binoculars, Gastonia trophy, and its credits.
        const auto alphaLoaded = pp::profile::loadProfileState(isoStore, "HunterAlpha");
        pp::require(alphaLoaded.has_value() && alphaLoaded->name == "HunterAlpha" &&
                        alphaLoaded->credits == alphaStartCredits - binoPrice + missionReward &&
                        alphaLoaded->unlockedEpisode == EpisodeRank{1, 2} &&
                        alphaLoaded->completedMissions.count(missionId) == 1u &&
                        alphaLoaded->trophies.size() == 1u &&
                        alphaLoaded->trophies[0].species == gastonia->speciesName &&
                        alphaLoaded->trophies[0].weight == 1950,
                    "corpus iso: HunterAlpha reload retains isolated state");
        if (binoPrice > 0) {
            pp::require(alphaLoaded->equippedEquipmentIds.count("Binoculars") == 1u,
                        "corpus iso: HunterAlpha retains equipped Binoculars");
        }
        pp::require(isoStore.loadEpisodeMarker("HunterAlpha", 1, 2).has_value() &&
                        !isoStore.loadEpisodeMarker("HunterBravo", 1, 2).has_value(),
                    "corpus iso: ep12.dat exists only for HunterAlpha");

        // Deleting HunterBravo removes only HunterBravo and preserves HunterAlpha intact.
        pp::require(isoCtrl.dispatchAction("main_menu").ok &&
                        isoCtrl.dispatchAction("profiles").ok &&
                        isoCtrl.selectHunter("HunterBravo").ok &&
                        isoCtrl.requestDeleteHunter("HunterBravo").ok &&
                        isoCtrl.confirmDeleteHunter().ok,
                    "corpus iso: delete HunterBravo via two-step confirm");
        const auto remainingProfiles = isoStore.listProfiles();
        pp::require(remainingProfiles.size() == 1u && remainingProfiles[0] == "HunterAlpha",
                    "corpus iso: only HunterAlpha remains after deleting HunterBravo");
        const auto alphaAfterDelete = pp::profile::loadProfileState(isoStore, "HunterAlpha");
        pp::require(alphaAfterDelete.has_value() &&
                        alphaAfterDelete->trophies.size() == 1u &&
                        alphaAfterDelete->trophies[0].species == gastonia->speciesName,
                    "corpus iso: HunterAlpha intact after deleting HunterBravo");
    }

    // Corpus-backed MenuController settings persistence & buildLaunchDescriptor() reload test:
    // confirm config.cfg cvars round-trip into launch descriptors across fresh MenuController instances.
    {
        ScopedTempDir cfgTmp("corpus_settings_launch_descriptor");
        const auto cfgRoot = pp::profile::SandboxRoot::fromPath(cfgTmp.dir);
        pp::profile::SandboxProfileStore cfgStore(cfgRoot);
        const std::string missionId = m11->objectName;

        {
            MenuController writerCtrl(cfgStore, catalog, &dinos, true);
            SettingsSnapshot custom;
            custom.hudEnabled = false;
            custom.ammoStringEnabled = false;
            custom.hudDepth = 5;
            custom.showWindEnabled = false;
            custom.scopeIndex = 4;
            custom.fov = 72;
            custom.autoReloadEnabled = false;
            writerCtrl.saveSettings(custom);

            pp::require(writerCtrl.createHunter("DescHunter", true).ok,
                        "corpus launch cfg: create DescHunter");
            pp::require(writerCtrl.dispatchAction("contracts").ok &&
                            writerCtrl.selectContract(missionId).ok &&
                            writerCtrl.dispatchAction("loadout").ok,
                        "corpus launch cfg: select mission & enter LoadoutStore");
            if (const auto* bino = catalog.findEquipment("Binoculars")) {
                (void)bino;
                pp::require(writerCtrl.purchaseItemAndSave(StoreItem::Kind::Equipment, "Binoculars", true).ok,
                            "corpus launch cfg: buy & equip Binoculars");
            }
            pp::require(writerCtrl.dispatchAction("briefing").ok &&
                            writerCtrl.currentScreen() == ScreenId::HuntBriefing,
                        "corpus launch cfg: enter HuntBriefing");

            const auto writerDesc = writerCtrl.buildLaunchDescriptor();
            pp::require(writerDesc.has_value() && writerDesc->isValid() &&
                            writerDesc->hunterName == "DescHunter" &&
                            writerDesc->contractObjectName == missionId &&
                            writerDesc->zoneName == m11->mapName &&
                            writerDesc->fov == 72 &&
                            !writerDesc->autoReloadEnabled &&
                            !writerDesc->hudEnabled,
                        "corpus launch cfg: writer descriptor captures custom config.cfg cvars");
        }

        // Fresh MenuController reloads last_hunter + config.cfg and rebuilds matching launch descriptor.
        {
            MenuController readerCtrl(cfgStore, catalog, &dinos, true);
            pp::require(readerCtrl.loadLastHunter(),
                        "corpus launch cfg: fresh controller loads DescHunter");
            const SettingsSnapshot reloadedCfg = readerCtrl.loadSettings();
            pp::require(reloadedCfg.lastHunter == "DescHunter" &&
                            !reloadedCfg.hudEnabled &&
                            !reloadedCfg.ammoStringEnabled &&
                            reloadedCfg.hudDepth == 5 &&
                            !reloadedCfg.showWindEnabled &&
                            reloadedCfg.scopeIndex == 4 &&
                            reloadedCfg.fov == 72 &&
                            !reloadedCfg.autoReloadEnabled,
                        "corpus launch cfg: all config.cfg cvars reloaded accurately");
            pp::require(readerCtrl.dispatchAction("contracts").ok &&
                            readerCtrl.selectContract(missionId).ok &&
                            readerCtrl.dispatchAction("briefing").ok,
                        "corpus launch cfg: fresh controller reaches HuntBriefing");
            const auto readerDesc = readerCtrl.buildLaunchDescriptor();
            pp::require(readerDesc.has_value() && readerDesc->isValid() &&
                            readerDesc->hunterName == "DescHunter" &&
                            readerDesc->contractObjectName == missionId &&
                            readerDesc->zoneName == m11->mapName &&
                            readerDesc->fov == 72 &&
                            !readerDesc->autoReloadEnabled &&
                            !readerDesc->hudEnabled,
                        "corpus launch cfg: reloaded descriptor preserves config.cfg cvars");
            if (catalog.findEquipment("Binoculars") != nullptr) {
                pp::require(std::find(readerDesc->equippedEquipmentIds.begin(),
                                      readerDesc->equippedEquipmentIds.end(),
                                      "Binoculars") != readerDesc->equippedEquipmentIds.end(),
                            "corpus launch cfg: reloaded descriptor retains equipped Binoculars");
            }
        }
    }

    // Corpus-backed MenuController corrupted-save recovery test: huge trophy_count,
    // out-of-range episode ranks, and whitespace-only hunter_name must degrade cleanly.
    {
        ScopedTempDir badTmp("corpus_corrupted_save_recovery");
        const auto badRoot = pp::profile::SandboxRoot::fromPath(badTmp.dir);
        pp::profile::SandboxProfileStore badStore(badRoot);
        badStore.createProfile("RecoverHunter");

        pp::SaveScript badPrefs;
        pp::profile::upsertSetRecord(badPrefs, "hunter_name", "   \t ", true);
        pp::profile::upsertSetInt(badPrefs, "credits", 500, false);
        pp::profile::upsertSetInt(badPrefs, "unlocked_base_ep", 99, false);
        pp::profile::upsertSetInt(badPrefs, "unlocked_sub_ep", -5, false);
        pp::profile::upsertSetInt(badPrefs, "trophy_count", 999999999, false);
        pp::profile::upsertSetRecord(badPrefs, "trophy_0",
                                     gastonia->speciesName + "|male|1750|" + m11->mapName + "|" + m11->displayName,
                                     true);
        pp::profile::upsertSetRecord(badPrefs, "trophy_1", "   |female|900|m|n", true);
        badStore.saveDinoPrefs("RecoverHunter", badPrefs);

        MenuController badCtrl(badStore, catalog, &dinos, true);
        pp::require(badCtrl.selectHunter("RecoverHunter").ok,
                    "corpus corrupt: selectHunter recovers from corrupted DinoPrefs.txt");
        const auto& prof = badCtrl.flow().activeProfile();
        pp::require(prof.has_value() && prof->name == "RecoverHunter",
                    "corpus corrupt: whitespace-only hunter_name falls back to directory name");
        pp::require(prof->unlockedEpisode == EpisodeRank{1, 1},
                    "corpus corrupt: out-of-range episode rank falls back to [1, 1]");
        pp::require(prof->trophies.size() == 1u &&
                        prof->trophies[0].species == gastonia->speciesName &&
                        prof->trophies[0].weight == 1750,
                    "corpus corrupt: huge trophy_count bounded and invalid entry skipped");
        pp::require(badCtrl.dispatchAction("trophy_room").ok &&
                        badCtrl.buildCurrentView().rows.size() == 1u,
                    "corpus corrupt: TrophyRoom renders recovered trophy cleanly");
    }

    // Corpus-backed MenuController invalid config.cfg negative-path test:
    // whitespace-only last_hunter, non-integer cl_fov, and negative cl_scopeindex
    // must degrade safely without throwing.
    {
        ScopedTempDir cfgTmp("corpus_invalid_config_recovery");
        const auto cfgRoot = pp::profile::SandboxRoot::fromPath(cfgTmp.dir);
        pp::profile::SandboxProfileStore cfgStore(cfgRoot);

        pp::profile::GameConfig badCfg;
        pp::profile::upsertSetRecord(badCfg.script, "last_hunter", "   \t ", true);
        pp::profile::upsertSetRecord(badCfg.script, "cl_fov", "not_an_int", true);
        pp::profile::upsertSetInt(badCfg.script, "cl_scopeindex", -5, false);
        pp::profile::upsertSetInt(badCfg.script, "cl_hud", 1, false);
        cfgStore.saveConfig(badCfg);

        MenuController cfgCtrl(cfgStore, catalog, &dinos, true);
        pp::require(!cfgCtrl.loadLastHunter(),
                    "corpus bad cfg: loadLastHunter returns false for whitespace-only last_hunter");
        const SettingsSnapshot snap = cfgCtrl.loadSettings();
        pp::require(snap.lastHunter.empty(),
                    "corpus bad cfg: whitespace-only last_hunter normalizes to empty");
        pp::require(snap.fov == 90,
                    "corpus bad cfg: non-integer cl_fov falls back to default 90");
        pp::require(snap.scopeIndex == -5,
                    "corpus bad cfg: integer cl_scopeindex preserved");
        pp::require(snap.hudEnabled,
                    "corpus bad cfg: valid cl_hud preserved");
        pp::require(cfgCtrl.createHunter("CfgOkHunter", true).ok &&
                        cfgStore.loadConfig().lastHunter() == "CfgOkHunter",
                    "corpus bad cfg: subsequent profile creation overwrites bad last_hunter cleanly");
    }

    // Corpus-backed SandboxProfileStore missing/corrupted/truncated trophies.txt test:
    // valid DinoPrefs.txt must still load cleanly into MenuController and TrophyRoom.
    {
        ScopedTempDir trTmp("corpus_corrupt_trophies_recovery");
        const auto trRoot = pp::profile::SandboxRoot::fromPath(trTmp.dir);
        pp::profile::SandboxProfileStore trStore(trRoot);

        HunterProfileState seeded;
        seeded.name = "TrophyRecoverHunter";
        seeded.credits = 600;
        seeded.trophies.push_back({gastonia->speciesName, "male", 1850, "cretaceous11.zon", "Starter"});
        pp::profile::saveProfileState(trStore, seeded, true);

        const auto trophiesPath =
            trRoot.resolveNested({"profiles", "TrophyRecoverHunter", pp::profile::kTrophiesFileName});

        // 1) Missing trophies.txt
        pp::require(trRoot.removeFileIfExists(trophiesPath), "corpus trophies: remove trophies.txt");
        pp::require(!trStore.loadTrophies("TrophyRecoverHunter").has_value(),
                    "corpus trophies: missing trophies.txt returns nullopt");
        {
            MenuController trCtrl(trStore, catalog, &dinos, true);
            pp::require(trCtrl.loadLastHunter() && trCtrl.flow().activeProfile().has_value(),
                        "corpus trophies: MenuController loads profile when trophies.txt is missing");
            pp::require(trCtrl.dispatchAction("trophy_room").ok &&
                            trCtrl.buildCurrentView().rows.size() == 1u,
                        "corpus trophies: TrophyRoom renders DinoPrefs trophy when trophies.txt is missing");
        }

        // 2) Truncated trophies.txt (2 lines instead of 6)
        trRoot.writeTextFileAtomic(trophiesPath, "1 0 0\r\n1 Gastonia male\r\n");
        const auto truncated = trStore.loadTrophies("TrophyRecoverHunter");
        pp::require(truncated.has_value() &&
                        truncated->status == pp::TrophyStatus::unsupported &&
                        !truncated->observed.has_value() &&
                        truncated->rawLines.size() == 2u,
                    "corpus trophies: truncated trophies.txt returns unsupported with rawLines");
        {
            MenuController trCtrl(trStore, catalog, &dinos, true);
            pp::require(trCtrl.loadLastHunter() &&
                            trCtrl.flow().activeProfile()->trophies.size() == 1u &&
                            trCtrl.flow().activeProfile()->trophies[0].species == gastonia->speciesName,
                        "corpus trophies: valid DinoPrefs unaffected by truncated trophies.txt");
        }

        // 3) Malformed 6-line trophies.txt (non-integer header)
        trRoot.writeTextFileAtomic(trophiesPath,
                                   "bad 0 0\r\n"
                                   "1 Gastonia male 1850 0 0 0 0 0 0 0 0\r\n"
                                   "0\r\n\r\n0\r\n\r\n");
        const auto malformed = trStore.loadTrophies("TrophyRecoverHunter");
        pp::require(malformed.has_value() &&
                        malformed->status == pp::TrophyStatus::unsupported &&
                        !malformed->observed.has_value() &&
                        malformed->rawLines.size() == 6u,
                    "corpus trophies: malformed 6-line trophies.txt returns unsupported");
    }

    // Corpus-backed SandboxProfileStore missing/corrupted/invalid-token ep*.dat test:
    // valid DinoPrefs.txt must still load cleanly into MenuController.
    {
        ScopedTempDir epTmp("corpus_corrupt_ep_recovery");
        const auto epRoot = pp::profile::SandboxRoot::fromPath(epTmp.dir);
        pp::profile::SandboxProfileStore epStore(epRoot);

        HunterProfileState seeded;
        seeded.name = "EpRecoverHunter";
        seeded.credits = 750;
        seeded.unlockedEpisode = EpisodeRank{1, 2};
        pp::profile::saveProfileState(epStore, seeded, true);

        const auto ep12Path = epRoot.resolveNested({"profiles", "EpRecoverHunter", "ep12.dat"});

        // 1) Missing ep12.dat
        pp::require(!epStore.loadEpisodeMarker("EpRecoverHunter", 1, 2).has_value(),
                    "corpus ep: missing ep12.dat returns nullopt");
        {
            MenuController epCtrl(epStore, catalog, &dinos, true);
            pp::require(epCtrl.loadLastHunter() &&
                            epCtrl.flow().activeProfile().has_value() &&
                            epCtrl.flow().activeProfile()->credits == 750 &&
                            epCtrl.flow().activeProfile()->unlockedEpisode == EpisodeRank{1, 2},
                        "corpus ep: valid DinoPrefs loads when ep12.dat is missing");
        }

        // 2) Invalid token (non-letters / wrong length)
        epRoot.writeTextFileAtomic(ep12Path, "12345\r\n");
        expectThrow([&] { (void)epStore.loadEpisodeMarker("EpRecoverHunter", 1, 2); },
                    "corpus ep: non-letter ep12.dat token throws");
        epRoot.writeTextFileAtomic(ep12Path, "ABC\r\n");
        expectThrow([&] { (void)epStore.loadEpisodeMarker("EpRecoverHunter", 1, 2); },
                    "corpus ep: short ep12.dat token throws");

        // 3) Extra line in ep12.dat
        epRoot.writeTextFileAtomic(ep12Path, "AbCdE\r\nEXTRA\r\n");
        expectThrow([&] { (void)epStore.loadEpisodeMarker("EpRecoverHunter", 1, 2); },
                    "corpus ep: multi-line ep12.dat throws");

        // Valid DinoPrefs.txt remains completely intact and loadable via MenuController.
        {
            MenuController epCtrl(epStore, catalog, &dinos, true);
            pp::require(epCtrl.loadLastHunter() &&
                            epCtrl.flow().activeProfile()->credits == 750 &&
                            epCtrl.flow().activeProfile()->unlockedEpisode == EpisodeRank{1, 2},
                        "corpus ep: valid DinoPrefs unaffected by corrupt ep12.dat");
        }

        // 4) Stray non-directory file in profiles/ and invalid/uppercase ep*.dat basenames.
        const auto strayFile = epRoot.resolveNested({"profiles", "StrayNotes.txt"});
        epRoot.writeTextFileAtomic(strayFile, "not a profile\r\n");
        const auto listed = epStore.listProfiles();
        pp::require(listed.size() == 1u && listed[0] == "EpRecoverHunter",
                    "corpus profiles: listProfiles ignores stray non-directory file");
        pp::require(!epStore.deleteProfile("StrayNotes.txt"),
                    "corpus profiles: deleteProfile refuses to delete stray non-directory file");
        pp::require(epRoot.readTextFileIfExists(strayFile).has_value(),
                    "corpus profiles: stray file remains intact after refused deleteProfile");
        expectThrow([] { pp::profile::SandboxRoot::validateEpisodeBasename("EP12.dat"); },
                    "corpus ep: uppercase EP12.dat rejected");
        expectThrow([] { pp::profile::SandboxRoot::validateEpisodeBasename("ep14.dat"); },
                    "corpus ep: out-of-range ep14.dat rejected");

        // 5) Atomic overwrite of config.cfg and DinoPrefs.txt preserves CRLF and leaves no .tmp siblings.
        pp::profile::GameConfig cfg1;
        cfg1.setLastHunter("EpRecoverHunter");
        cfg1.setFov(70);
        epStore.saveConfig(cfg1);

        pp::profile::GameConfig cfg2;
        cfg2.setLastHunter("EpRecoverHunter");
        cfg2.setFov(85);
        cfg2.setHudEnabled(false);
        epStore.saveConfig(cfg2);

        const auto cfgPath = epRoot.resolveChild(pp::profile::kConfigFileName);
        const std::string cfgRaw = epRoot.readTextFile(cfgPath);
        pp::require(!cfgRaw.empty() && cfgRaw.find("\r\n") != std::string::npos,
                    "corpus atomic overwrite: config.cfg contains CRLF");
        for (std::size_t i = 0; i < cfgRaw.size(); ++i) {
            pp::require(cfgRaw[i] != '\n' || (i > 0 && cfgRaw[i - 1] == '\r'),
                        "corpus atomic overwrite: config.cfg has no bare LF");
        }
        pp::require(!epRoot.readTextFileIfExists(epRoot.resolveChild("config.cfg.tmp")).has_value(),
                    "corpus atomic overwrite: no leftover config.cfg.tmp");
        const auto cfgReloaded = epStore.loadConfig();
        pp::require(cfgReloaded.fov() == 85 && cfgReloaded.hudEnabled() == 0,
                    "corpus atomic overwrite: updated config.cfg values loaded");

        auto prefsBefore = epStore.loadDinoPrefs("EpRecoverHunter");
        pp::require(prefsBefore.has_value(), "corpus atomic overwrite: DinoPrefs loaded before overwrite");
        pp::profile::upsertSetInt(*prefsBefore, "credits", 999, false);
        epStore.saveDinoPrefs("EpRecoverHunter", *prefsBefore);

        const auto prefsPath = epRoot.resolveNested({"profiles", "EpRecoverHunter", pp::profile::kDinoPrefsFileName});
        const std::string prefsRaw = epRoot.readTextFile(prefsPath);
        pp::require(!prefsRaw.empty() && prefsRaw.find("\r\n") != std::string::npos,
                    "corpus atomic overwrite: DinoPrefs.txt contains CRLF");
        for (std::size_t i = 0; i < prefsRaw.size(); ++i) {
            pp::require(prefsRaw[i] != '\n' || (i > 0 && prefsRaw[i - 1] == '\r'),
                        "corpus atomic overwrite: DinoPrefs.txt has no bare LF");
        }
        const auto prefsTmp = epRoot.resolveNested({"profiles", "EpRecoverHunter", "DinoPrefs.txt.tmp"});
        pp::require(!epRoot.readTextFileIfExists(prefsTmp).has_value(),
                    "corpus atomic overwrite: no leftover DinoPrefs.txt.tmp");
        const auto prefsReloaded = epStore.loadDinoPrefs("EpRecoverHunter");
        pp::require(prefsReloaded.has_value() &&
                        pp::profile::getLastSetInt(*prefsReloaded, "credits") == 999,
                    "corpus atomic overwrite: updated DinoPrefs.txt credits loaded");
    }
}

void testMenuControllerAndSettings() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("controller_settings");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    const std::string missionsText =
        "object Mission\n{\n}\n"
        "object Mission11:Mission\n{\n"
        "  set name \"Starter\"\n"
        "  set trigger1 \"Gastonia 200 dontCare 1 1 13 0 0 0 0 1 0\"\n"
        "}\n"
        "object Mission12:Mission\n{\n"
        "  set name \"Second Hunt\"\n"
        "  set trigger1 \"TRex 500 dontCare 1 1 13 0 0 0 0 1 0\"\n"
        "}\n";
    const std::string projectilesText =
        "object Projectile\n{\n  set DmgType 1\n}\n"
        "object TrankProj:Projectile\n{\n  set Name \"Tranq Pistol\"\n  set Price 200\n  set BaseEpisode 1\n  set SubEpisode 1\n}\n";
    const std::string equipText =
        "object Binoculars\n{\n  set Name \"Binoculars\"\n  set Price 300\n  set BaseEpisode 1\n  set SubEpisode 1\n}\n";
    const std::string dinosText =
        "object Dinosaur\n{\n  set Carnivore false\n  set Weight \"100:200:150:250:100:200:150:250\"\n}\n"
        "object Gastonia:Dinosaur\n{\n  set Desc \"Armored grazer.\"\n}\n";

    const auto catalog = CareerCatalog::build(
        pp::parseMissionScript(missionsText),
        pp::parseProjectileScript(projectilesText),
        pp::parseEquipmentScript(equipText));
    const auto dinos = DinopediaCatalog::buildFromSss(dinosText);

    MenuController ctrl(store, catalog, &dinos, true);

    // Settings round-trip covering all verified cvars.
    SettingsSnapshot s;
    s.lastHunter = "";
    s.hudEnabled = false;
    s.ammoStringEnabled = false;
    s.hudDepth = 3;
    s.showWindEnabled = false;
    s.scopeIndex = 2;
    s.fov = 75;
    s.autoReloadEnabled = false;
    ctrl.saveSettings(s);

    const SettingsSnapshot loaded = ctrl.loadSettings();
    pp::require(!loaded.hudEnabled && !loaded.ammoStringEnabled && loaded.hudDepth == 3 &&
                    !loaded.showWindEnabled && loaded.scopeIndex == 2 && loaded.fov == 75 &&
                    !loaded.autoReloadEnabled,
                "settings cvars round-trip through config.cfg");
    const auto settingsVm = buildSettingsView(loaded);
    pp::require(settingsVm.screenKey == "settings" && settingsVm.rows.size() == 20u &&
                    settingsVm.findRow("cl_fov")->value == "75" &&
                    settingsVm.findRow("game_autoreload")->value == "Off" &&
                    settingsVm.findRow("interfacemusic")->value == "On" &&
                    settingsVm.findRow("quickexitmenu")->value == "Off" &&
                    settingsVm.findRow("snd_3denabled")->value == "On" &&
                    settingsVm.findRow("snd_music")->value == "On" &&
                    settingsVm.findRow("ambient_animals")->value == "On" &&
                    settingsVm.findRow("gfx_fastscopes")->value == "Off" &&
                    settingsVm.findRow("snd_3dresolution")->value == "0" &&
                    settingsVm.findRow("snd_3dsoftware")->value == "Off" &&
                    settingsVm.findRow("inp_aiming_nload")->value == "Off" &&
                    settingsVm.findRow("inp_slope")->value == "On" &&
                    settingsVm.findRow("cl_lgunimage")->value == "Off" &&
                    settingsVm.findRow("cfg_sysprofile")->value == "0" &&
                    settingsVm.findRow("game_projectiles")->value == "On",
                "settings view-model reflects loaded cvars");

    // Disabled MainMenu action before profile exists.
    pp::require(!ctrl.dispatchAction("contracts").ok, "contracts action blocked without profile");
    pp::require(ctrl.dispatchAction("profiles").ok && ctrl.currentScreen() == ScreenId::ProfileSelect,
                "dispatch profiles -> ProfileSelect");

    // Create two hunters and verify two-step delete confirmation.
    pp::require(ctrl.dispatchAction("create", "TempHunter").ok, "create TempHunter");
    pp::require(ctrl.dispatchAction("create", "MainHunter").ok, "create MainHunter");
    pp::require(ctrl.dispatchAction("delete", "TempHunter").ok && ctrl.isConfirmingDeleteHunter(),
                "delete request sets confirmation flag");
    pp::require(ctrl.dispatchAction("cancel_delete").ok && !ctrl.isConfirmingDeleteHunter(),
                "cancel_delete clears confirmation flag");
    pp::require(store.listProfiles().size() == 2u, "cancel_delete keeps TempHunter");

    pp::require(ctrl.dispatchAction("delete", "TempHunter").ok, "re-request delete TempHunter");
    pp::require(ctrl.dispatchAction("confirm_delete").ok && !ctrl.isConfirmingDeleteHunter(),
                "confirm_delete removes TempHunter");
    pp::require(store.listProfiles().size() == 1u && store.listProfiles()[0] == "MainHunter",
                "only MainHunter remains");

    // Full career flow driven via MenuController + persistence.
    pp::require(ctrl.dispatchAction("continue").ok && ctrl.currentScreen() == ScreenId::ContractSelect,
                "continue -> ContractSelect");
    pp::require(!ctrl.dispatchAction("select_contract", "Mission12").ok,
                "controller enforces episode gate on Mission12");
    pp::require(ctrl.dispatchAction("select_contract", "Mission11").ok,
                "controller selects Mission11");
    pp::require(ctrl.dispatchAction("loadout").ok && ctrl.currentScreen() == ScreenId::LoadoutStore,
                "loadout -> LoadoutStore");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Weapon, "TrankProj", true).ok,
                "purchase & equip TrankProj");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Equipment, "Binoculars", true).ok,
                "purchase & equip Binoculars");
    pp::require(ctrl.dispatchAction("briefing").ok && ctrl.currentScreen() == ScreenId::HuntBriefing,
                "briefing -> HuntBriefing");
    pp::require(ctrl.dispatchAction("launch").ok && ctrl.currentScreen() == ScreenId::Loading,
                "launch -> Loading");
    pp::require(ctrl.flow().transitionTo(ScreenId::InHunt).ok, "Loading -> InHunt");

    PostHuntOutcome outcome;
    outcome.succeeded = true;
    outcome.missionObjectName = "Mission11";
    outcome.prizeMoney = 200;
    outcome.elapsedSeconds = 65;
    outcome.trophy = TrophyRecord{"Gastonia", "female", 1800, "cretaceous11.zon", "Starter"};
    pp::require(ctrl.completeHuntAndSave(outcome, true).ok, "completeHuntAndSave");
    pp::require(ctrl.currentScreen() == ScreenId::PostHuntSummary, "now on PostHuntSummary");

    // Reload from sandbox and verify progression + purchases + trophy persisted.
    const auto reloaded = loadProfileState(store, "MainHunter");
    pp::require(reloaded.has_value(), "reloaded MainHunter exists");
    pp::require(reloaded->unlockedEpisode == EpisodeRank{1, 2}, "episode unlocked to 1.2");
    pp::require(reloaded->equippedWeaponId == "TrankProj", "equipped weapon persisted");
    pp::require(reloaded->equippedEquipmentIds.count("Binoculars") == 1u, "equipped gear persisted");
    pp::require(reloaded->trophies.size() == 1u && reloaded->credits == 700, "trophy & credits persisted");
    pp::require(store.loadEpisodeMarker("MainHunter", 1, 2).has_value(), "ep12.dat written");
    pp::require(ctrl.buildCurrentView().screenId == ScreenId::PostHuntSummary, "current view is PostHuntSummary");
}

void testStoreAssetsAndTrophyRoomController() {
    using namespace pp::profile;
    using namespace pp::ui;

    // 1) Store asset key normalization and index matching.
    std::unordered_set<std::string> index;
    index.insert(pp::ui::detail::store_assets::normalizeAssetKey("ssm:Models\\Weapons\\Trank.ssm"));
    index.insert(pp::ui::detail::store_assets::basenameLower(
        pp::ui::detail::store_assets::normalizeAssetKey("Models\\Weapons\\Trank.ssm")));
    index.insert(pp::ui::detail::store_assets::normalizeAssetKey("trank_icon"));

    StoreItem okItem;
    okItem.kind = StoreItem::Kind::Weapon;
    okItem.id = "TrankProj";
    okItem.ssmSource = "models/weapons/trank.ssm";
    okItem.ssmName = "SSM:TRANK_ICON";
    const auto okCheck = validateStoreItemAssets(okItem, index);
    pp::require(okCheck.hasReference && okCheck.sourceFound && okCheck.nameFound && okCheck.ok(),
                "store asset check matches normalized ssmSource and ssmName");

    StoreItem missingItem;
    missingItem.kind = StoreItem::Kind::Equipment;
    missingItem.id = "MissingGear";
    missingItem.ssmSource = "models/equip/missing.ssm";
    const auto missingCheck = validateStoreItemAssets(missingItem, index);
    pp::require(missingCheck.hasReference && !missingCheck.sourceFound && !missingCheck.ok(),
                "store asset check flags missing ssmSource");

    StoreItem noRefItem;
    noRefItem.kind = StoreItem::Kind::Equipment;
    noRefItem.id = "NoRefGear";
    const auto noRefCheck = validateStoreItemAssets(noRefItem, index);
    pp::require(!noRefCheck.hasReference && noRefCheck.ok(),
                "store asset check passes items with no asset reference");

    // 2) TrophyRoomGallery info cards & export text.
    const std::vector<TrophyRecord> trophies = {
        {"Gastonia", "male", 1800, "cretaceous11.zon", "Starter"},
        {"TRex", "female", 9500, "cretaceous22.zon", "Apex Hunt"},
        {"Gastonia", "female", 2400, "cretaceous12.zon", "Heavier"},
    };
    const auto gallery = TrophyRoomGallery::build(trophies);
    const auto card0 = gallery.buildInfoCard(0);
    pp::require(card0.has_value() && !card0->isPersonalBest &&
                    card0->signAssetKey == "ssm:trophy_sign_gastonia",
                "trophy info card for non-best slot 0");
    const auto card2 = gallery.buildInfoCardByActor("Trophy-Gastonia-2");
    pp::require(card2.has_value() && card2->isPersonalBest &&
                    card2->title == "Gastonia (Personal Best)",
                "trophy info card by actor name marks personal best");
    const std::string exported = gallery.exportInfoText(TrophySortOrder::WeightDescending, "Gastonia");
    pp::require(exported.find("2400 lbs") < exported.find("1800 lbs"),
                "exported trophy info text respects sort order and species filter");

    // 3) MenuController Trophy Room sorting & filtering actions.
    ScopedTempDir tmp("trophy_controller");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    const std::string missionsText = "object Mission\n{\n}\n";
    const auto catalog = CareerCatalog::build(
        pp::parseMissionScript(missionsText),
        pp::parseProjectileScript(""),
        pp::parseEquipmentScript(""));

    MenuController ctrl(store, catalog);
    HunterProfileState hunter;
    hunter.name = "TrophyHunter";
    hunter.trophies = trophies;
    pp::require(ctrl.flow().selectProfile(hunter).ok, "select TrophyHunter");
    pp::require(ctrl.dispatchAction("trophy_room").ok && ctrl.currentScreen() == ScreenId::TrophyRoom,
                "dispatch trophy_room -> TrophyRoom");

    auto vm = ctrl.buildCurrentView();
    pp::require(vm.rows.size() == 3u && vm.rows[0].title == "Gastonia", "default slot sort");

    pp::require(ctrl.dispatchAction("sort_weight").ok, "dispatch sort_weight");
    vm = ctrl.buildCurrentView();
    pp::require(vm.rows[0].title == "TRex" && vm.rows[0].value == "9500 lbs",
                "sort_weight puts heaviest first");

    pp::require(ctrl.dispatchAction("sort_species").ok, "dispatch sort_species");
    vm = ctrl.buildCurrentView();
    pp::require(vm.rows[0].title == "Gastonia" && vm.rows[2].title == "TRex",
                "sort_species orders alphabetically");

    pp::require(ctrl.dispatchAction("cycle_sort").ok &&
                    ctrl.trophySortOrder() == TrophySortOrder::SlotIndex,
                "cycle_sort wraps to SlotIndex");

    pp::require(ctrl.dispatchAction("filter_species", "Gastonia").ok, "dispatch filter_species");
    vm = ctrl.buildCurrentView();
    pp::require(vm.rows.size() == 2u && vm.findAction("clear_filter")->enabled,
                "filter_species narrows rows and enables clear_filter");

    pp::require(ctrl.dispatchAction("clear_filter").ok, "dispatch clear_filter");
    vm = ctrl.buildCurrentView();
    pp::require(vm.rows.size() == 3u && !vm.findAction("clear_filter")->enabled,
                "clear_filter restores all rows");

    const auto inspected = ctrl.inspectTrophyActor("Trophy-TRex-1");
    pp::require(inspected.has_value() && inspected->isPersonalBest &&
                    inspected->missionLabel == "Apex Hunt",
                "inspectTrophyActor returns TrophyRoomInfoCard");
}

void testMenuControllerEdgeCasesAndStoreDiagnostics() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("controller_edges");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    const std::string missionsText =
        "object Mission\n{\n}\n"
        "object Mission11:Mission\n{\n"
        "  set name \"Starter\"\n"
        "  set trigger1 \"Gastonia 200 dontCare 1 1 13 0 0 0 0 1 0\"\n"
        "}\n";
    const std::string projectilesText =
        "object Projectile\n{\n  set DmgType 1\n}\n"
        "object TrankProj:Projectile\n{\n  set Name \"Tranq Pistol\"\n  set Price 200\n"
        "  set BaseEpisode 1\n  set SubEpisode 1\n}\n";
    const std::string equipText =
        "object Binoculars\n{\n  set Name \"Binoculars\"\n  set Price 150\n"
        "  set BaseEpisode 1\n  set SubEpisode 1\n}\n";

    const auto catalog = CareerCatalog::build(
        pp::parseMissionScript(missionsText),
        pp::parseProjectileScript(projectilesText),
        pp::parseEquipmentScript(equipText));

    MenuController ctrl(store, catalog);

    // 1) loadLastHunter with no config.cfg / last_hunter returns false.
    pp::require(!ctrl.loadLastHunter(), "loadLastHunter returns false when empty");

    // 2) Delete edge cases with no active profile or pending confirmation.
    pp::require(!ctrl.requestDeleteHunter("").ok, "requestDeleteHunter empty with no active profile fails");
    pp::require(!ctrl.confirmDeleteHunter().ok, "confirmDeleteHunter without pending delete fails");

    // 3) selectHunter validation & missing profile rejection.
    pp::require(!ctrl.selectHunter("").ok, "selectHunter rejects empty name");
    pp::require(!ctrl.selectHunter("../escape").ok, "selectHunter rejects traversal component");
    pp::require(!ctrl.selectHunter("DoesNotExist").ok, "selectHunter rejects missing profile");

    // 4) Create, select, persist last_hunter, and verify loadLastHunter round-trip.
    pp::require(ctrl.createHunter("HunterOne", false).ok, "createHunter HunterOne without select");
    pp::require(ctrl.createHunter("HunterTwo", true).ok, "createHunter HunterTwo with select");
    pp::require(ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "HunterTwo",
                "HunterTwo is active");

    // Cancel pending delete when switching hunters via selectHunter.
    pp::require(ctrl.requestDeleteHunter("HunterTwo").ok && ctrl.isConfirmingDeleteHunter(),
                "pending delete set for HunterTwo");
    pp::require(ctrl.selectHunter("HunterOne").ok && !ctrl.isConfirmingDeleteHunter(),
                "selectHunter switches to HunterOne and clears pending delete");
    pp::require(store.loadConfig().lastHunter() == "HunterOne",
                "selectHunter persists last_hunter");

    // Fresh controller loads HunterOne via loadLastHunter.
    MenuController ctrlReloaded(store, catalog);
    pp::require(ctrlReloaded.loadLastHunter() &&
                    ctrlReloaded.flow().activeProfile().has_value() &&
                    ctrlReloaded.flow().activeProfile()->name == "HunterOne",
                "loadLastHunter restores HunterOne");

    // Deleting active profile clears activeProfile and last_hunter.
    pp::require(ctrlReloaded.requestDeleteHunter("").ok, "requestDeleteHunter active profile");
    pp::require(ctrlReloaded.confirmDeleteHunter().ok, "confirmDeleteHunter active profile");
    pp::require(!ctrlReloaded.flow().activeProfile().has_value(),
                "deleting active profile clears activeProfile");
    pp::require(store.loadConfig().lastHunter().empty(),
                "deleting last_hunter clears config.cfg last_hunter");

    // Pointing last_hunter at a missing profile causes loadLastHunter to return false.
    GameConfig staleCfg = store.loadConfig();
    staleCfg.setLastHunter("HunterOne");
    store.saveConfig(staleCfg);
    pp::require(!ctrlReloaded.loadLastHunter(), "loadLastHunter returns false for deleted profile");

    // 5) equipWeaponAndSave / equipEquipmentAndSave reject unowned gear and persist owned gear.
    pp::require(ctrl.selectHunter("HunterTwo").ok, "re-select HunterTwo");
    pp::require(ctrl.flow().transitionTo(ScreenId::ContractSelect).ok, "to ContractSelect");
    pp::require(ctrl.flow().transitionTo(ScreenId::LoadoutStore).ok, "to LoadoutStore");

    pp::require(!ctrl.equipWeaponAndSave("TrankProj").ok,
                "equipWeaponAndSave rejects unowned weapon");
    pp::require(!ctrl.equipEquipmentAndSave("Binoculars", true).ok,
                "equipEquipmentAndSave rejects unowned equipment");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Weapon, "TrankProj", false).ok,
                "purchase TrankProj without auto-equip");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Equipment, "Binoculars", false).ok,
                "purchase Binoculars without auto-equip");
    pp::require(ctrl.equipWeaponAndSave("TrankProj").ok, "equip owned TrankProj");
    pp::require(ctrl.equipEquipmentAndSave("Binoculars", true).ok, "equip owned Binoculars");

    auto saved = loadProfileState(store, "HunterTwo");
    pp::require(saved.has_value() && saved->equippedWeaponId == "TrankProj" &&
                    saved->equippedEquipmentIds.count("Binoculars") == 1u,
                "equipWeaponAndSave / equipEquipmentAndSave persisted");

    pp::require(ctrl.equipEquipmentAndSave("Binoculars", false).ok, "unequip owned Binoculars");
    saved = loadProfileState(store, "HunterTwo");
    pp::require(saved.has_value() && saved->equippedEquipmentIds.empty(),
                "unequip persisted to DinoPrefs.txt");

    // 6) StoreAssetReport integration into buildLoadoutStoreView and MenuController.
    StoreAssetReport report;
    StoreAssetCheck weaponCheck;
    weaponCheck.kind = StoreItem::Kind::Weapon;
    weaponCheck.itemId = "TrankProj";
    weaponCheck.hasReference = true;
    weaponCheck.ssmSource = "models/trank.ssm";
    weaponCheck.sourceFound = true;
    report.checks.push_back(weaponCheck);

    StoreAssetCheck equipCheck;
    equipCheck.kind = StoreItem::Kind::Equipment;
    equipCheck.itemId = "Binoculars";
    equipCheck.hasReference = true;
    equipCheck.ssmSource = "models/missing_bino.ssm";
    equipCheck.sourceFound = false;
    report.checks.push_back(equipCheck);

    pp::require(report.okCount() == 1u && report.missingCount() == 1u,
                "StoreAssetReport counts ok and missing");
    pp::require(report.summaryLine() == "Store assets: 1/2 OK (1 missing)",
                "StoreAssetReport summaryLine exact format");

    ctrl.setStoreAssetReport(&report);
    pp::require(ctrl.storeAssetReport() == &report, "storeAssetReport getter matches");
    const auto storeVm = ctrl.buildCurrentView();
    pp::require(storeVm.screenId == ScreenId::LoadoutStore, "on LoadoutStore view");
    bool hasSummary = false;
    for (const auto& line : storeVm.summaryLines) {
        if (line == "Store assets: 1/2 OK (1 missing)") hasSummary = true;
    }
    pp::require(hasSummary, "LoadoutStore view surfaces StoreAssetReport summary");
    const auto* trankRow = storeVm.findRow("TrankProj");
    const auto* binoRow = storeVm.findRow("Binoculars");
    pp::require(trankRow != nullptr && trankRow->subtitle == "Weapon",
                "valid asset row has clean subtitle");
    pp::require(binoRow != nullptr && binoRow->subtitle == "Equipment [Missing asset]" &&
                    binoRow->badge == "Owned",
                "missing asset row appends diagnostic without altering Owned badge");

    // 7) clearTrophySpeciesFilter direct API clears active filter and restores rows.
    ctrl.flow().transitionTo(ScreenId::ContractSelect);
    ctrl.flow().transitionTo(ScreenId::TrophyRoom);
    HunterProfileState withTrophies = *ctrl.flow().activeProfile();
    withTrophies.trophies = {
        {"Gastonia", "male", 1900, "cretaceous11.zon", "M1"},
        {"TRex", "female", 9100, "cretaceous22.zon", "M2"},
    };
    ctrl.flow().selectProfile(withTrophies);
    ctrl.flow().transitionTo(ScreenId::TrophyRoom);
    ctrl.setTrophySpeciesFilter("Gastonia");
    pp::require(ctrl.trophySpeciesFilter() == "Gastonia", "filter set");
    pp::require(ctrl.buildCurrentView().rows.size() == 1u, "filter narrows to 1 trophy");
    ctrl.clearTrophySpeciesFilter();
    pp::require(ctrl.trophySpeciesFilter().empty(), "clearTrophySpeciesFilter clears string");
    const auto restoredVm = ctrl.buildCurrentView();
    pp::require(restoredVm.rows.size() == 2u && !restoredVm.findAction("clear_filter")->enabled,
                "clearTrophySpeciesFilter restores all rows and disables clear_filter");
}

void testDinopediaFilterAndSessionBridge() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("dinopedia_bridge");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    const std::string missionsText =
        "object Mission\n{\n}\n"
        "object Mission11:Mission\n{\n"
        "  set name \"Starter\"\n"
        "  set mapname \"cretaceous11.zon\"\n"
        "  set timeOfDay \"06:30\"\n"
        "  set winWeight 1500\n"
        "  set winTime 300\n"
        "  set trophyHunt true\n"
        "  set trigger1 \"Gastonia 450 dontCare 1 1 13 0 0 0 0 1 0\"\n"
        "}\n";
    const std::string projectilesText =
        "object Projectile\n{\n  set DmgType 1\n}\n"
        "object TrankProj:Projectile\n{\n  set Name \"Tranq Pistol\"\n  set Price 200\n"
        "  set BaseEpisode 1\n  set SubEpisode 1\n}\n";
    const std::string equipText =
        "object CoverScent\n{\n  set Name \"Cover Scent\"\n  set Price 100\n"
        "  set BaseEpisode 1\n  set SubEpisode 1\n}\n";
    const std::string dinosText =
        "object Dinosaur\n{\n  set Weight \"100:200:150:250:100:200:150:250\"\n}\n"
        "object Herbivore:Dinosaur\n{\n  set Carnivore false\n}\n"
        "object Carnivore:Dinosaur\n{\n  set Carnivore true\n}\n"
        "object Gastonia:Herbivore\n{\n  set Desc \"Armored grazer.\"\n}\n"
        "object TRex:Carnivore\n{\n  set Desc \"Apex predator.\"\n}\n"
        "object Raptor:Carnivore\n{\n  set Desc \"Pack hunter.\"\n}\n";

    const auto catalog = CareerCatalog::build(
        pp::parseMissionScript(missionsText),
        pp::parseProjectileScript(projectilesText),
        pp::parseEquipmentScript(equipText));
    const auto dinos = DinopediaCatalog::buildFromSss(dinosText);

    MenuController ctrl(store, catalog, &dinos);

    // 1) Dinopedia diet filter state & dispatch actions.
    pp::require(ctrl.dispatchAction("dinopedia").ok && ctrl.currentScreen() == ScreenId::Dinopedia,
                "navigate MainMenu -> Dinopedia");
    pp::require(!ctrl.dinopediaDietFilter().has_value(), "dinopedia filter initially unset");

    auto vm = ctrl.buildCurrentView();
    pp::require(vm.rows.size() == 3u, "unfiltered Dinopedia lists all 3 species");
    pp::require(vm.findAction("filter_carnivore") != nullptr &&
                    vm.findAction("filter_herbivore") != nullptr &&
                    vm.findAction("clear_diet_filter") != nullptr &&
                    !vm.findAction("clear_diet_filter")->enabled,
                "Dinopedia filter actions present and clear_diet_filter disabled initially");

    pp::require(ctrl.dispatchAction("filter_carnivore").ok, "dispatch filter_carnivore");
    pp::require(ctrl.dinopediaDietFilter().has_value() && *ctrl.dinopediaDietFilter(),
                "filter_carnivore sets true");
    vm = ctrl.buildCurrentView();
    pp::require(vm.rows.size() == 2u && vm.findAction("clear_diet_filter")->enabled,
                "filter_carnivore narrows to 2 carnivores and enables clear_diet_filter");
    bool hasCarnSummary = false;
    for (const auto& line : vm.summaryLines) {
        if (line == "Filter: Carnivores") hasCarnSummary = true;
    }
    pp::require(hasCarnSummary, "Dinopedia summary line shows Filter: Carnivores");

    pp::require(ctrl.dispatchAction("filter_herbivore").ok, "dispatch filter_herbivore");
    pp::require(ctrl.dinopediaDietFilter().has_value() && !*ctrl.dinopediaDietFilter(),
                "filter_herbivore sets false");
    vm = ctrl.buildCurrentView();
    pp::require(vm.rows.size() == 1u && vm.rows[0].id == "Gastonia",
                "filter_herbivore narrows to Gastonia");
    bool hasHerbSummary = false;
    for (const auto& line : vm.summaryLines) {
        if (line == "Filter: Herbivores") hasHerbSummary = true;
    }
    pp::require(hasHerbSummary, "Dinopedia summary line shows Filter: Herbivores");

    pp::require(ctrl.dispatchAction("clear_diet_filter").ok, "dispatch clear_diet_filter");
    pp::require(!ctrl.dinopediaDietFilter().has_value(), "clear_diet_filter resets optional");
    vm = ctrl.buildCurrentView();
    pp::require(vm.rows.size() == 3u && !vm.findAction("clear_diet_filter")->enabled,
                "clear_diet_filter restores all 3 species");

    ctrl.setDinopediaDietFilter(true);
    pp::require(ctrl.buildCurrentView().rows.size() == 2u, "setDinopediaDietFilter(true) filters");
    ctrl.clearDinopediaDietFilter();
    pp::require(ctrl.buildCurrentView().rows.size() == 3u, "clearDinopediaDietFilter resets");

    // 2) CareerSessionBridge & MenuController::buildLaunchDescriptor.
    HuntLaunchDescriptor emptyDesc;
    pp::require(!emptyDesc.isValid(), "empty HuntLaunchDescriptor is invalid");
    pp::require(!ctrl.buildLaunchDescriptor().has_value(),
                "buildLaunchDescriptor returns nullopt before briefing");

    SettingsSnapshot settings;
    settings.fov = 80;
    settings.autoReloadEnabled = false;
    settings.hudEnabled = false;
    ctrl.saveSettings(settings);

    pp::require(ctrl.dispatchAction("main_menu").ok, "back to MainMenu");
    pp::require(ctrl.createHunter("BridgeHunter", true).ok, "create BridgeHunter");
    pp::require(ctrl.dispatchAction("contracts").ok, "to ContractSelect");
    pp::require(ctrl.dispatchAction("select_contract", "Mission11").ok, "select Mission11");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Weapon, "TrankProj", true).ok,
                "purchase & equip TrankProj");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Equipment, "CoverScent", true).ok,
                "purchase & equip CoverScent");
    pp::require(ctrl.dispatchAction("briefing").ok, "enter HuntBriefing");

    const auto desc = ctrl.buildLaunchDescriptor();
    pp::require(desc.has_value() && desc->isValid(), "launch descriptor present and valid");
    pp::require(desc->hunterName == "BridgeHunter", "descriptor hunterName");
    pp::require(desc->contractObjectName == "Mission11" && desc->contractDisplayName == "Starter",
                "descriptor contract names");
    pp::require(desc->zoneName == "cretaceous11.zon" && desc->timeOfDay == "06:30",
                "descriptor zone and timeOfDay");
    pp::require(desc->rewardCredits == 450 && desc->winTimeSeconds == 300 &&
                    desc->winWeight == 1500 && desc->isTrophyHunt,
                "descriptor contract rules");
    pp::require(desc->weaponId == "TrankProj" && desc->equippedEquipmentIds.size() == 1u &&
                    desc->equippedEquipmentIds[0] == "CoverScent",
                "descriptor loadout");
    pp::require(desc->fov == 80 && !desc->autoReloadEnabled && !desc->hudEnabled,
                "descriptor settings snapshot");
}

void testFlowTraceAndResetFilters() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("flow_trace_filters");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    const std::string missionsText = "object Mission\n{\n}\n";
    const std::string dinosText =
        "object Dinosaur\n{\n  set Weight \"100:200:150:250:100:200:150:250\"\n}\n"
        "object Gastonia:Dinosaur\n{\n  set Carnivore false\n}\n"
        "object TRex:Dinosaur\n{\n  set Carnivore true\n}\n";
    const auto catalog = CareerCatalog::build(
        pp::parseMissionScript(missionsText),
        pp::parseProjectileScript(""),
        pp::parseEquipmentScript(""));
    const auto dinos = DinopediaCatalog::buildFromSss(dinosText);

    ScreenFlowTrace trace;
    MenuController ctrl(store, catalog, &dinos);
    ctrl.setFlowTrace(&trace);
    pp::require(ctrl.flowTrace() == &trace, "flowTrace getter returns attached pointer");

    pp::require(!ctrl.dispatchAction("contracts").ok, "contracts blocked before profile");
    pp::require(ctrl.dispatchAction("dinopedia").ok, "navigate to dinopedia");
    pp::require(ctrl.dispatchAction("filter_carnivore").ok, "filter carnivores");
    pp::require(ctrl.dispatchAction("profiles").ok == false, "profiles unknown on dinopedia");

    pp::require(trace.size() == 4u, "trace recorded 4 dispatches");
    pp::require(trace.failureCount() == 2u, "trace recorded 2 failures");
    pp::require(trace.entries()[0].fromScreen == ScreenId::MainMenu &&
                    trace.entries()[0].toScreen == ScreenId::MainMenu &&
                    !trace.entries()[0].ok,
                "trace captured blocked contracts action");
    pp::require(trace.entries()[1].fromScreen == ScreenId::MainMenu &&
                    trace.entries()[1].toScreen == ScreenId::Dinopedia &&
                    trace.entries()[1].ok,
                "trace captured navigation to dinopedia");

    const std::string transcript = trace.formatTranscript();
    pp::require(transcript.find("0: mainmenu --[contracts]--> mainmenu [FAIL]") != std::string::npos,
                "transcript formats failed action");
    pp::require(transcript.find("1: mainmenu --[dinopedia]--> dinopedia_screen [OK]") != std::string::npos,
                "transcript formats navigation transition");

    ctrl.setTrophySpeciesFilter("TRex");
    pp::require(ctrl.trophySpeciesFilter() == "TRex" && ctrl.dinopediaDietFilter().has_value(),
                "both filters active before resetFilters");
    ctrl.resetFilters();
    pp::require(ctrl.trophySpeciesFilter().empty() && !ctrl.dinopediaDietFilter().has_value(),
                "resetFilters clears both trophy and dinopedia filters");

    trace.clear();
    pp::require(trace.empty() && trace.size() == 0u && trace.failureCount() == 0u,
                "trace clear resets entries");
}

void testTrophyTieAndInfoCardFormatting() {
    using namespace pp::ui;

    const std::vector<TrophyRecord> trophies = {
        {"Gastonia", "male", 2400, "cretaceous11.zon", "First Tie"},
        {"Gastonia", "", 2400, "cretaceous12.zon", "Second Tie"},
        {"Gastonia", "female", 1800, "cretaceous13.zon", "Lighter"},
    };
    const auto gallery = TrophyRoomGallery::build(trophies);
    pp::require(gallery.totalCount() == 3u && gallery.speciesCount() == 1u,
                "tie gallery counts 3 trophies and 1 species");

    const auto bests = gallery.personalBests();
    pp::require(bests.size() == 1u && bests[0]->slotIndex == 0u,
                "multi-trophy species tie awards personal best to first slot only");

    const auto sorted = gallery.sortedSigns(TrophySortOrder::WeightDescending);
    pp::require(sorted.size() == 3u &&
                    sorted[0]->slotIndex == 0u &&
                    sorted[1]->slotIndex == 1u &&
                    sorted[2]->slotIndex == 2u,
                "WeightDescending breaks equal-weight ties by slotIndex ascending");

    const auto card0 = gallery.buildInfoCard(0);
    const auto card1 = gallery.buildInfoCard(1);
    pp::require(card0.has_value() && card1.has_value(), "tie info cards present");
    pp::require(card0->isPersonalBest && card0->title == "Gastonia (Personal Best)",
                "card0 marked Personal Best");
    pp::require(!card1->isPersonalBest && card1->title == "Gastonia",
                "card1 not marked Personal Best");
    pp::require(card1->sexLabel == "unknown", "empty sex defaults to unknown");

    const std::string text0 = card0->formatText();
    pp::require(text0.find("Gastonia (Personal Best)\n") == 0u &&
                    text0.find("Actor: Trophy-Gastonia-0\n") != std::string::npos &&
                    text0.find("Sign: ssm:trophy_sign_gastonia\n") != std::string::npos &&
                    text0.find("Weight: 2400 lbs\n") != std::string::npos &&
                    text0.find("Sex: male\n") != std::string::npos &&
                    text0.find("Mission: First Tie\n") != std::string::npos &&
                    text0.find("Zone: cretaceous11.zon\n") != std::string::npos,
                "card0 formatText contains all expected fields");

    const std::string exported = gallery.exportInfoText(TrophySortOrder::WeightDescending, "gastonia");
    const std::size_t posFirst = exported.find("First Tie");
    const std::size_t posSecond = exported.find("Second Tie");
    const std::size_t posLighter = exported.find("Lighter");
    pp::require(posFirst != std::string::npos && posSecond != std::string::npos &&
                    posLighter != std::string::npos &&
                    posFirst < posSecond && posSecond < posLighter,
                "exportInfoText preserves deterministic tie ordering");
}

void testStoreTraceAndScreenEdgeCases() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("store_trace_vm_edges");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    // Contract with no display name, no description, no timeOfDay.
    const std::string missionsText =
        "object Mission\n{\n  set mapname \"cretaceous11.zon\"\n}\n"
        "object Mission11:Mission\n{\n"
        "  set trigger1 \"Gastonia 0 dontCare 1 1 11 0 0 0 0 1 0\"\n"
        "}\n";
    const std::string projectilesText =
        "object Projectile\n{\n  set DmgType 1\n}\n"
        "object TrankProj:Projectile\n{\n"
        "  set Name \"Tranq Pistol\"\n"
        "  set Price 200\n"
        "  set BaseEpisode 1\n"
        "  set SubEpisode 1\n"
        "}\n";
    const std::string equipText =
        "object CoverScent\n{\n"
        "  set Name \"Cover Scent\"\n"
        "  set Price 100\n"
        "  set BaseEpisode 1\n"
        "  set SubEpisode 1\n"
        "}\n";

    CareerCatalog catalog = CareerCatalog::build(
        pp::parseMissionScript(missionsText),
        pp::parseProjectileScript(projectilesText),
        pp::parseEquipmentScript(equipText));
    pp::require(catalog.contracts.size() == 1u, "edge catalog has 1 contract");
    // Explicitly clear displayName to test fallback behavior even if parser sets it.
    catalog.contracts[0].displayName.clear();

    ScreenFlowTrace trace;
    MenuController ctrl(store, catalog);
    ctrl.setFlowTrace(&trace);

    // 1) ScreenViewModel empty-state / fallback checks.
    const auto emptyBriefing = buildHuntBriefingView(ctrl.flow());
    pp::require(emptyBriefing.title == "Hunt Briefing" &&
                    !emptyBriefing.summaryLines.empty() &&
                    emptyBriefing.summaryLines[0] == "No briefing prepared.",
                "empty briefing view falls back cleanly");

    const auto emptySummary = buildPostHuntSummaryView(ctrl.flow());
    pp::require(emptySummary.title == "Hunt Summary" &&
                    !emptySummary.summaryLines.empty() &&
                    emptySummary.summaryLines[0] == "No hunt outcome recorded.",
                "empty post-hunt summary falls back cleanly");

    pp::require(ctrl.createHunter("EdgeHunter", true).ok, "create EdgeHunter");
    pp::require(ctrl.dispatchAction("contracts").ok, "to ContractSelect");
    const auto contractVm = buildContractSelectView(ctrl.flow(), catalog, true);
    pp::require(contractVm.rows.size() == 1u && contractVm.rows[0].title == "Mission11",
                "contract row title falls back to objectName when displayName is empty");

    // 2) Store transaction tracing (success and failure paths).
    pp::require(ctrl.selectContract("Mission11").ok, "select Mission11");
    pp::require(ctrl.dispatchAction("loadout").ok, "to LoadoutStore");

    pp::require(!ctrl.equipWeaponAndSave("TrankProj").ok, "equip unowned weapon fails");
    pp::require(!ctrl.equipEquipmentAndSave("CoverScent", true).ok, "equip unowned equipment fails");
    pp::require(!ctrl.purchaseItemAndSave(StoreItem::Kind::Weapon, "NoSuchWeapon").ok,
                "purchase missing weapon fails");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Weapon, "TrankProj", false).ok,
                "purchase TrankProj succeeds");
    pp::require(ctrl.equipWeaponAndSave("TrankProj").ok, "equip owned TrankProj succeeds");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Equipment, "CoverScent", true).ok,
                "purchase & equip CoverScent succeeds");
    pp::require(ctrl.equipEquipmentAndSave("CoverScent", false).ok,
                "unequip CoverScent succeeds");

    auto hasTrace = [&](std::string_view actionId, std::string_view payload, bool ok) {
        for (const auto& e : trace.entries()) {
            if (e.actionId == actionId && e.payload == payload && e.ok == ok) {
                return true;
            }
        }
        return false;
    };
    pp::require(hasTrace("equip_weapon", "TrankProj", false), "trace records failed equip_weapon");
    pp::require(hasTrace("equip_equipment", "CoverScent", false),
                "trace records failed equip_equipment");
    pp::require(hasTrace("purchase_item", "NoSuchWeapon", false),
                "trace records failed purchase_item");
    pp::require(hasTrace("purchase_item", "TrankProj", true),
                "trace records successful purchase_item");
    pp::require(hasTrace("equip_weapon", "TrankProj", true),
                "trace records successful equip_weapon");
    pp::require(hasTrace("purchase_item", "CoverScent", true),
                "trace records successful equipment purchase_item");
    pp::require(hasTrace("unequip_equipment", "CoverScent", true),
                "trace records successful unequip_equipment");

    // 3) Briefing view with empty displayName/description/timeOfDay & failed zero-prize summary.
    pp::require(ctrl.dispatchAction("briefing").ok, "to HuntBriefing");
    const auto briefingVm = ctrl.buildCurrentView();
    pp::require(briefingVm.title == "Hunt Briefing",
                "briefing title falls back when contractDisplayName is empty");
    pp::require(briefingVm.rows.size() == 1u && briefingVm.rows[0].title == "TrankProj",
                "briefing carries equipped weapon without unequipped gear");

    pp::require(ctrl.dispatchAction("launch").ok, "to Loading");
    pp::require(ctrl.flow().transitionTo(ScreenId::InHunt).ok, "to InHunt");

    PostHuntOutcome failed;
    failed.succeeded = false;
    failed.missionObjectName.clear();
    failed.prizeMoney = 0;
    failed.elapsedSeconds = 42;
    pp::require(ctrl.completeHuntAndSave(failed, false).ok, "complete failed hunt");

    const auto summaryVm = ctrl.buildCurrentView();
    pp::require(summaryVm.title == "Mission Failed", "failed hunt summary title");
    pp::require(summaryVm.rows.empty(), "failed hunt without trophy has no trophy rows");
    bool hasMissionLine = false;
    bool hasZeroPrize = false;
    for (const auto& line : summaryVm.summaryLines) {
        if (line.rfind("Mission:", 0) == 0u) hasMissionLine = true;
        if (line == "Prize money: 0") hasZeroPrize = true;
    }
    pp::require(!hasMissionLine, "empty missionObjectName omits blank Mission line");
    pp::require(hasZeroPrize, "zero-prize hunt prints Prize money: 0");
}

void testHunterDirectTracingAndSettingsRoundTrip() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("hunter_trace_settings");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    const std::string missionsText =
        "object Mission\n{\n}\n"
        "object Mission11:Mission\n{\n"
        "  set name \"Starter\"\n"
        "  set mapname \"cretaceous11.zon\"\n"
        "  set trigger1 \"Gastonia 200 dontCare 1 1 13 0 0 0 0 1 0\"\n"
        "}\n";
    const auto catalog = CareerCatalog::build(
        pp::parseMissionScript(missionsText),
        pp::parseProjectileScript(""),
        pp::parseEquipmentScript(""));

    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    auto countTrace = [&](std::string_view actionId, std::string_view payload, bool ok) {
        std::size_t count = 0;
        for (const auto& e : trace.entries()) {
            if (e.actionId == actionId && e.payload == payload && e.ok == ok) {
                ++count;
            }
        }
        return count;
    };

    // 1) Direct-call hunter lifecycle tracing (failure + success paths).
    pp::require(!ctrl.createHunter("").ok, "direct createHunter empty fails");
    pp::require(!ctrl.createHunter("../bad").ok, "direct createHunter traversal fails");
    pp::require(ctrl.createHunter("Alpha", true).ok, "direct createHunter Alpha succeeds");
    pp::require(!ctrl.selectHunter("").ok, "direct selectHunter empty fails");
    pp::require(!ctrl.selectHunter("Missing").ok, "direct selectHunter missing fails");
    pp::require(ctrl.selectHunter("Alpha").ok, "direct selectHunter Alpha succeeds");
    pp::require(!ctrl.requestDeleteHunter("../bad").ok, "direct requestDeleteHunter traversal fails");
    pp::require(ctrl.requestDeleteHunter("Alpha").ok, "direct requestDeleteHunter Alpha succeeds");
    ctrl.cancelDeleteHunter();
    pp::require(!ctrl.confirmDeleteHunter().ok, "direct confirmDeleteHunter without pending fails");
    pp::require(ctrl.requestDeleteHunter("").ok, "direct requestDeleteHunter active profile succeeds");
    pp::require(ctrl.confirmDeleteHunter().ok, "direct confirmDeleteHunter Alpha succeeds");
    pp::require(!ctrl.selectContract("NoMission").ok, "direct selectContract missing fails");
    ctrl.resetFilters();

    pp::require(countTrace("create", "", false) == 1u, "trace empty create failure");
    pp::require(countTrace("create", "../bad", false) == 1u, "trace traversal create failure");
    pp::require(countTrace("create", "Alpha", true) == 1u, "trace Alpha create success");
    pp::require(countTrace("select_profile", "", false) == 1u, "trace empty select failure");
    pp::require(countTrace("select_profile", "Missing", false) == 1u, "trace missing select failure");
    pp::require(countTrace("select_profile", "Alpha", true) == 1u, "trace Alpha select success");
    pp::require(countTrace("delete", "../bad", false) == 1u, "trace traversal delete failure");
    pp::require(countTrace("delete", "Alpha", true) == 2u, "trace Alpha delete requests (explicit + active)");
    pp::require(countTrace("cancel_delete", "", true) == 1u, "trace cancel_delete");
    pp::require(countTrace("confirm_delete", "", false) == 1u, "trace confirm_delete failure");
    pp::require(countTrace("confirm_delete", "Alpha", true) == 1u, "trace confirm_delete success");
    pp::require(countTrace("select_contract", "NoMission", false) == 1u, "trace select_contract failure");
    pp::require(countTrace("reset_filters", "", true) == 1u, "trace reset_filters");

    // 2) Verify dispatchAction delegates without double-recording trace entries.
    trace.clear();
    pp::require(ctrl.dispatchAction("profiles").ok, "dispatch profiles");
    pp::require(ctrl.dispatchAction("create", "Beta").ok, "dispatch create Beta");
    pp::require(countTrace("create", "Beta", true) == 1u, "dispatch create records exactly once");
    pp::require(ctrl.dispatchAction("continue").ok, "dispatch continue to contracts");
    pp::require(ctrl.dispatchAction("select_contract", "Mission11").ok, "dispatch select_contract");
    pp::require(countTrace("select_contract", "Mission11", true) == 1u,
                "dispatch select_contract records exactly once");
    pp::require(ctrl.dispatchAction("back").ok, "back to main menu");
    pp::require(ctrl.dispatchAction("profiles").ok, "back to profiles");
    pp::require(ctrl.dispatchAction("delete", "Beta").ok, "dispatch delete Beta");
    pp::require(countTrace("delete", "Beta", true) == 1u, "dispatch delete records exactly once");
    pp::require(ctrl.dispatchAction("cancel_delete").ok, "dispatch cancel_delete");
    pp::require(countTrace("cancel_delete", "", true) == 1u, "dispatch cancel_delete records exactly once");
    pp::require(ctrl.dispatchAction("delete", "Beta").ok, "dispatch delete Beta again");
    pp::require(ctrl.dispatchAction("confirm_delete").ok, "dispatch confirm_delete");
    pp::require(countTrace("confirm_delete", "Beta", true) == 1u,
                "dispatch confirm_delete records exactly once");

    // 3) buildSettingsView round-trip with empty last_hunter and extreme integer cvars.
    SettingsSnapshot edge;
    edge.lastHunter = "";
    edge.hudEnabled = false;
    edge.ammoStringEnabled = false;
    edge.hudDepth = -42;
    edge.showWindEnabled = false;
    edge.scopeIndex = 99;
    edge.fov = 140;
    edge.autoReloadEnabled = false;
    ctrl.saveSettings(edge);
    pp::require(countTrace("save_settings", "", true) == 1u, "trace save_settings");

    const SettingsSnapshot loaded = ctrl.loadSettings();
    pp::require(loaded.lastHunter.empty(), "empty last_hunter round-trips");
    pp::require(!loaded.hudEnabled && !loaded.ammoStringEnabled &&
                    !loaded.showWindEnabled && !loaded.autoReloadEnabled,
                "disabled boolean cvars round-trip");
    pp::require(loaded.hudDepth == -42 && loaded.scopeIndex == 99 && loaded.fov == 140,
                "extreme integer cvars round-trip");

    const auto vmEmpty = buildSettingsView(loaded);
    pp::require(vmEmpty.screenKey == "settings" && vmEmpty.summaryLines.empty(),
                "buildSettingsView omits Last hunter summary when empty");
    pp::require(vmEmpty.findRow("cl_huddepth") != nullptr &&
                    vmEmpty.findRow("cl_huddepth")->value == "-42",
                "cl_huddepth row formats negative value");
    pp::require(vmEmpty.findRow("cl_scopeindex") != nullptr &&
                    vmEmpty.findRow("cl_scopeindex")->value == "99",
                "cl_scopeindex row formats high value");
    pp::require(vmEmpty.findRow("cl_fov") != nullptr &&
                    vmEmpty.findRow("cl_fov")->value == "140",
                "cl_fov row formats extreme value");
    pp::require(vmEmpty.findRow("cl_hud") != nullptr &&
                    vmEmpty.findRow("cl_hud")->value == "Off",
                "cl_hud row shows Off");
    pp::require(vmEmpty.findRow("game_autoreload") != nullptr &&
                    vmEmpty.findRow("game_autoreload")->value == "Off",
                "game_autoreload row shows Off");

    // Non-empty last_hunter adds summary line.
    SettingsSnapshot named = loaded;
    named.lastHunter = "EdgeConfigHunter";
    named.fov = 45;
    ctrl.saveSettings(named);
    const auto vmNamed = buildSettingsView(ctrl.loadSettings());
    pp::require(vmNamed.summaryLines.size() == 1u &&
                    vmNamed.summaryLines[0] == "Last hunter: EdgeConfigHunter",
                "buildSettingsView includes Last hunter summary when set");
    pp::require(vmNamed.findRow("cl_fov") != nullptr &&
                    vmNamed.findRow("cl_fov")->value == "45",
                "cl_fov updates to 45");
}

void testTrophyExportAndMultiWordSpeciesPersistence() {
    using namespace pp::profile;
    using namespace pp::ui;

    // 1) TrophyRoomGallery::exportInfoText when empty.
    const TrophyRoomGallery emptyGallery = TrophyRoomGallery::build({});
    pp::require(emptyGallery.totalCount() == 0u && emptyGallery.speciesCount() == 0u,
                "empty gallery has zero counts");
    pp::require(emptyGallery.exportInfoText(TrophySortOrder::SlotIndex).empty(),
                "empty gallery exportInfoText (SlotIndex) is empty");
    pp::require(emptyGallery.exportInfoText(TrophySortOrder::WeightDescending).empty(),
                "empty gallery exportInfoText (WeightDescending) is empty");
    pp::require(emptyGallery.exportInfoText(TrophySortOrder::SpeciesAscending, "Gastonia").empty(),
                "empty gallery exportInfoText with filter is empty");

    // 2) exportInfoText filtered to a species with no trophies.
    const TrophyRoomGallery nonEmpty = TrophyRoomGallery::build({
        {"Gastonia", "female", 1850, "cretaceous11.zon", "Starter"},
        {"TRex", "male", 9200, "cretaceous22.zon", "Apex"},
    });
    pp::require(nonEmpty.exportInfoText(TrophySortOrder::WeightDescending, "NoSuchSpecies").empty(),
                "exportInfoText returns empty when filter matches no trophies");
    pp::require(nonEmpty.exportInfoText(TrophySortOrder::SpeciesAscending, "   ").find("TRex") != std::string::npos,
                "exportInfoText treats whitespace-only filter as unfiltered");

    // 3) toObservedTrophy sanitization with multi-word species/sex and empty fallbacks.
    const TrophyRecord multiWord{"Tyrannosaurus Rex", "alpha male", 11400,
                                 "cretaceous22.zon", "Apex Predator Hunt"};
    const pp::TrophyObserved obsMulti = toObservedTrophy(multiWord, 2);
    pp::require(obsMulti.header[0] == 2 && obsMulti.rowPrefix == 1,
                "toObservedTrophy preserves totalTrophies header and rowPrefix");
    pp::require(obsMulti.firstWord == "Tyrannosaurus_Rex" &&
                    obsMulti.secondWord == "alpha_male" &&
                    obsMulti.rowValues[0] == 11400,
                "toObservedTrophy replaces spaces with underscores in firstWord/secondWord");

    const TrophyRecord blank{"", "", 500, "cretaceous11.zon", "Fallback"};
    const pp::TrophyObserved obsBlank = toObservedTrophy(blank, 1);
    pp::require(obsBlank.firstWord == "Unknown" && obsBlank.secondWord == "unknown",
                "toObservedTrophy falls back to Unknown/unknown for empty species/sex");

    // 4) saveProfileState / loadProfileState round-trip with multi-word species names.
    ScopedTempDir tmp("multiword_species_save");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    HunterProfileState hunter;
    hunter.name = "MultiWordHunter";
    hunter.credits = 1250;
    hunter.trophies.push_back(multiWord);
    hunter.trophies.push_back(TrophyRecord{"Styracosaurus Albertensis", "beta female", 4300,
                                           "cretaceous12.zon", "Horned Charge"});
    saveProfileState(store, hunter);

    const auto reloaded = loadProfileState(store, "MultiWordHunter");
    pp::require(reloaded.has_value() && reloaded->trophies.size() == 2u,
                "multi-word trophies reloaded from DinoPrefs.txt");
    pp::require(reloaded->trophies[0].species == "Tyrannosaurus Rex" &&
                    reloaded->trophies[0].sex == "alpha male" &&
                    reloaded->trophies[0].weight == 11400 &&
                    reloaded->trophies[0].missionName == "Apex Predator Hunt",
                "first multi-word trophy preserved losslessly");
    pp::require(reloaded->trophies[1].species == "Styracosaurus Albertensis" &&
                    reloaded->trophies[1].sex == "beta female" &&
                    reloaded->trophies[1].weight == 4300,
                "second multi-word trophy preserved losslessly");

    const auto savedTrophyFile = store.loadTrophies("MultiWordHunter");
    pp::require(savedTrophyFile.has_value() &&
                    savedTrophyFile->status == pp::TrophyStatus::observedSixLine &&
                    savedTrophyFile->observed.has_value() &&
                    savedTrophyFile->observed->firstWord == "Tyrannosaurus_Rex" &&
                    savedTrophyFile->observed->secondWord == "alpha_male" &&
                    savedTrophyFile->observed->header[0] == 2 &&
                    savedTrophyFile->observed->rowValues[0] == 11400,
                "trophies.txt stores sanitized single-token multi-word species and total count");
}

void testProfileAdapterAndSandboxEdgeCases() {
    using namespace pp::profile;
    using namespace pp::ui;

    // 1) Duplicate `set` keys: upsertSetRecord/upsertSetInt must update the LAST entry
    //    so getLastSetValue/getLastSetInt observe the updated value.
    pp::SaveScript dupScript = pp::parseSaveScript(
        "set last_hunter \"First\"\r\n"
        "set last_hunter \"Second\"\r\n"
        "set cl_fov 60\r\n"
        "set cl_fov 65\r\n");
    upsertSetRecord(dupScript, "last_hunter", "Third", true);
    upsertSetInt(dupScript, "cl_fov", 85, false);
    pp::require(getLastSetValue(dupScript, "last_hunter") == std::optional<std::string>("Third"),
                "upsertSetRecord updates last duplicate key");
    pp::require(getLastSetInt(dupScript, "cl_fov") == std::optional<std::int32_t>(85),
                "upsertSetInt updates last duplicate key");

    ScopedTempDir tmp("adapter_edges");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    // 2) Negative trophy_count and out-of-range episode ranks.
    store.createProfile("NegHunter");
    pp::SaveScript negPrefs = pp::parseSaveScript(
        "set hunter_name \"NegHunter\"\r\n"
        "set unlocked_base_ep 9\r\n"
        "set unlocked_sub_ep 0\r\n"
        "set trophy_count -5\r\n"
        "set trophy_0 \"Gastonia|male|1800|cretaceous11.zon|Starter\"\r\n");
    store.saveDinoPrefs("NegHunter", negPrefs);
    const auto negLoaded = loadProfileState(store, "NegHunter");
    pp::require(negLoaded.has_value(), "NegHunter loads cleanly");
    pp::require(negLoaded->unlockedEpisode == EpisodeRank{1, 1},
                "out-of-range episode ranks reset to 1.1");
    pp::require(negLoaded->trophies.empty(), "negative trophy_count yields zero trophies");

    // 3) Huge corrupted trophy_count + malformed trophy_i entries.
    store.createProfile("CorruptHunter");
    pp::SaveScript corruptPrefs = pp::parseSaveScript(
        "set hunter_name \"CorruptHunter\"\r\n"
        "set trophy_count 2000000000\r\n"
        "set trophy_0 \"Gastonia|male|2200|cretaceous11.zon|Valid\"\r\n"
        "set trophy_1 \"Missing|Pipes|100\"\r\n"
        "set trophy_2 \"|male|300|map.zon|EmptySpecies\"\r\n"
        "set trophy_3 \"TRex|female|not_a_number|map.zon|BadWeight\"\r\n");
    store.saveDinoPrefs("CorruptHunter", corruptPrefs);
    const auto corruptLoaded = loadProfileState(store, "CorruptHunter");
    pp::require(corruptLoaded.has_value(), "CorruptHunter loads without OOM or hang");
    pp::require(corruptLoaded->trophies.size() == 2u,
                "malformed trophy_1 and empty-species trophy_2 skipped; valid & bad-weight kept");
    pp::require(corruptLoaded->trophies[0].species == "Gastonia" &&
                    corruptLoaded->trophies[0].weight == 2200,
                "valid trophy_0 preserved");
    pp::require(corruptLoaded->trophies[1].species == "TRex" &&
                    corruptLoaded->trophies[1].weight == 0,
                "non-numeric weight defaults to 0");
}

void testCareerFlowAndStoreAssetsEdgeCases() {
    using namespace pp::ui;

    // 1) CareerFlow: duplicate purchase idempotency, negative price rejection,
    //    unowned equip/unequip behavior, and finishHunt credit/totalEarned saturation.
    CareerCatalog cat;
    StoreItem cheapWeapon;
    cheapWeapon.kind = StoreItem::Kind::Weapon;
    cheapWeapon.id = "StarterGun";
    cheapWeapon.displayName = "Starter Gun";
    cheapWeapon.price = 100;
    cheapWeapon.baseEpisode = 1;
    cheapWeapon.subEpisode = 1;
    cat.weapons.push_back(cheapWeapon);

    StoreItem negItem;
    negItem.kind = StoreItem::Kind::Equipment;
    negItem.id = "BadPriceGear";
    negItem.displayName = "Bad Price";
    negItem.price = -50;
    negItem.baseEpisode = 1;
    negItem.subEpisode = 1;
    cat.equipment.push_back(negItem);

    pp::ui::ContractEntry contract;
    contract.objectName = "Mission11";
    contract.displayName = "Edge Mission";
    contract.mapName = "cretaceous11.zon";
    contract.rewardCredits = 250;
    contract.requiredBaseEpisode = 1;
    contract.requiredSubEpisode = 1;
    cat.contracts.push_back(contract);

    CareerFlow flow;
    HunterProfileState hp;
    hp.name = "EdgeCareer";
    hp.credits = 200;
    pp::require(flow.selectProfile(hp).ok, "select EdgeCareer profile");

    // Duplicate purchase is idempotent and does not double-charge.
    pp::require(flow.purchaseItem(cat, StoreItem::Kind::Weapon, "StarterGun").ok,
                "first purchase of StarterGun succeeds");
    pp::require(flow.activeProfile()->credits == 100, "first purchase deducts 100");
    pp::require(flow.purchaseItem(cat, StoreItem::Kind::Weapon, "startergun").ok,
                "duplicate case-insensitive purchase succeeds idempotently");
    pp::require(flow.activeProfile()->credits == 100, "duplicate purchase does not charge twice");

    // Negative price must be rejected without mutating credits or ownership.
    pp::require(!flow.purchaseItem(cat, StoreItem::Kind::Equipment, "BadPriceGear").ok,
                "negative price item rejected");
    pp::require(flow.activeProfile()->credits == 100 &&
                    flow.activeProfile()->ownedEquipment.empty(),
                "negative price rejection leaves credits and inventory unchanged");

    // Equip/unequip edge cases.
    pp::require(!flow.equipWeapon("").ok, "equipWeapon empty fails");
    pp::require(!flow.equipWeapon("UnownedGun").ok, "equipWeapon unowned fails");
    pp::require(flow.equipEquipment("NotOwned", false).ok,
                "unequipping unowned equipment succeeds idempotently");

    // finishHunt rejects outside InHunt.
    PostHuntOutcome outcome;
    outcome.succeeded = true;
    outcome.missionObjectName = "Mission11";
    outcome.prizeMoney = 500;
    pp::require(!flow.finishHunt(outcome).ok, "finishHunt rejected outside InHunt");

    // finishHunt saturates credits and totalEarned at INT64_MAX.
    flow.activeProfile()->credits = std::numeric_limits<std::int64_t>::max() - 100;
    flow.activeProfile()->totalEarned = std::numeric_limits<std::int64_t>::max() - 50;
    pp::require(flow.transitionTo(ScreenId::ContractSelect).ok, "to ContractSelect");
    pp::require(flow.selectContract(cat, "Mission11", true).ok, "select Mission11");
    pp::require(flow.enterHuntBriefing().ok, "enter HuntBriefing");
    pp::require(flow.transitionTo(ScreenId::Loading).ok, "to Loading");
    pp::require(flow.transitionTo(ScreenId::InHunt).ok, "to InHunt");
    pp::require(flow.finishHunt(outcome).ok, "finishHunt with near-max credits succeeds");
    pp::require(flow.activeProfile()->credits == std::numeric_limits<std::int64_t>::max(),
                "credits saturated at INT64_MAX");
    pp::require(flow.activeProfile()->totalEarned == std::numeric_limits<std::int64_t>::max(),
                "totalEarned saturated at INT64_MAX");

    // 2) Finish hunt with empty-species trophy and out-of-range EpisodeRank.
    HunterProfileState badRank;
    badRank.name = "ClampHunter";
    badRank.unlockedEpisode = EpisodeRank{99, -3};
    pp::require(flow.selectProfile(badRank).ok, "select ClampHunter with out-of-range rank");
    pp::require(flow.activeProfile()->unlockedEpisode == EpisodeRank{4, 1},
                "selectProfile clamps out-of-range EpisodeRank to [1..4, 1..3]");
    EpisodeRank lowRank{0, 0};
    lowRank.clamp();
    pp::require(lowRank == EpisodeRank{1, 1}, "EpisodeRank::clamp lifts 0.0 to 1.1");

    pp::require(flow.transitionTo(ScreenId::ContractSelect).ok, "to ContractSelect for empty trophy");
    pp::require(flow.selectContract(cat, "Mission11", true).ok, "select Mission11 for empty trophy");
    pp::require(flow.enterHuntBriefing().ok, "enter HuntBriefing for empty trophy");
    pp::require(flow.transitionTo(ScreenId::Loading).ok, "to Loading for empty trophy");
    pp::require(flow.transitionTo(ScreenId::InHunt).ok, "to InHunt for empty trophy");
    PostHuntOutcome emptyTrophyWin;
    emptyTrophyWin.succeeded = true;
    emptyTrophyWin.missionObjectName = "Mission11";
    emptyTrophyWin.prizeMoney = 100;
    emptyTrophyWin.trophy = TrophyRecord{"", "male", 500, "cretaceous11.zon", "Starter"};
    pp::require(flow.finishHunt(emptyTrophyWin).ok, "finishHunt with empty-species trophy succeeds");
    pp::require(flow.activeProfile()->trophies.empty(),
                "finishHunt skips empty-species trophy to match persistence invariant");
    pp::require(flow.activeProfile()->completedMissions.count("Mission11") == 1u,
                "finishHunt records completed mission");

    // 3) StoreAssetReport: empty report, duplicate/empty key normalization, ssm: & slash handling.
    StoreAssetReport emptyReport;
    pp::require(emptyReport.checks.empty() && emptyReport.okCount() == 0u &&
                    emptyReport.missingCount() == 0u &&
                    emptyReport.summaryLine() == "Store assets: 0/0 OK",
                "empty StoreAssetReport formats 0/0 OK");

    using namespace pp::ui::detail::store_assets;
    std::unordered_set<std::string> index;
    const std::string norm1 = normalizeAssetKey("SSM:Models\\Weapons\\Trank.ssm");
    index.insert(norm1);
    index.insert(basenameLower(norm1));
    index.insert(normalizeAssetKey("models/weapons/trank.ssm")); // duplicate
    index.insert(normalizeAssetKey("BinoIcon.ssm"));
    pp::require(matchesIndex(index, "models/weapons/trank.ssm") &&
                    matchesIndex(index, "TRANK.SSM") &&
                    !matchesIndex(index, ""),
                "matchesIndex handles ssm: prefix, slashes, basename, and empty query");

    StoreItem matchBoth;
    matchBoth.kind = StoreItem::Kind::Weapon;
    matchBoth.id = "Trank";
    matchBoth.ssmSource = "models/weapons/trank.ssm";
    matchBoth.ssmName = "SSM:BinoIcon.SSM";

    StoreItem noRef;
    noRef.kind = StoreItem::Kind::Equipment;
    noRef.id = "NoRefItem";

    StoreItem missingItem;
    missingItem.kind = StoreItem::Kind::Equipment;
    missingItem.id = "MissingItem";
    missingItem.ssmSource = "models/missing.ssm";

    StoreAssetReport report;
    for (const auto* item : {&matchBoth, &noRef, &missingItem}) {
        StoreAssetCheck c = validateStoreItemAssets(*item, index);
        if (c.hasReference) ++report.referencedItems;
        if (c.sourceFound) ++report.matchedSourceCount;
        if (c.nameFound) ++report.matchedNameCount;
        report.checks.push_back(std::move(c));
    }
    pp::require(report.checks.size() == 3u && report.referencedItems == 2u &&
                    report.matchedSourceCount == 1u && report.matchedNameCount == 1u &&
                    report.okCount() == 2u && report.missingCount() == 1u,
                "StoreAssetReport tracks referenced/matched/ok/missing counts");
    pp::require(report.summaryLine() == "Store assets: 2/3 OK (1 missing)",
                "StoreAssetReport summaryLine matches");
    const auto* trankCheck = report.find("trank");
    pp::require(trankCheck != nullptr && trankCheck->ok() &&
                    trankCheck->sourceFound && trankCheck->nameFound,
                "StoreAssetReport::find case-insensitive match with normalized source/name");
    const auto* noRefCheck = report.find("NoRefItem");
    pp::require(noRefCheck != nullptr && !noRefCheck->hasReference && noRefCheck->ok(),
                "item without asset reference counts as OK");
    const auto* missCheck = report.find("MissingItem");
    pp::require(missCheck != nullptr && !missCheck->ok() && !missCheck->sourceFound,
                "missing asset flagged correctly");
}

void testDinopediaAndScreenModelEdgeCases() {
    using namespace pp::ui;

    // 1) StatRange8::parse boundary and malformed inputs.
    pp::require(!StatRange8::parse("").valid, "empty StatRange8 invalid");
    pp::require(!StatRange8::parse("1:2:3:4:5:6:7").valid, "7-token StatRange8 invalid");
    pp::require(!StatRange8::parse("1:2:3:4:5:6:7:8:9").valid, "9-token StatRange8 invalid");
    pp::require(!StatRange8::parse("1:2:3:4:5:6:7:8:").valid, "trailing colon StatRange8 invalid");
    pp::require(!StatRange8::parse(" 1:2:3:4:5:6:7:8").valid, "leading whitespace StatRange8 invalid");
    pp::require(!StatRange8::parse("1:2:3:4:bad:6:7:8").valid, "non-numeric StatRange8 invalid");
    pp::require(!StatRange8::parse("1:2:3:4:5:6:7:9999999999999").valid,
                "int32 overflow StatRange8 invalid");
    const auto validRange = StatRange8::parse("10:20:30:40:5:25:35:50");
    pp::require(validRange.valid && validRange.minValue() == 5 && validRange.maxValue() == 50,
                "valid 8-token StatRange8 parses min/max correctly");

    // 2) DinopediaCatalog inheritance cycles, multi-level carnivore ancestor, malformed pairs.
    const std::string edgeSss =
        "object Dinosaur\n{\n  set numlegs 2\n}\n"
        "object Herbivore:Dinosaur\n{\n  set carnivore false\n}\n"
        "object Carnivore:Dinosaur\n{\n  set carnivore true\n}\n"
        "object SelfCycle:SelfCycle\n{\n  set desc \"Self loop\"\n  set weight \"bad\"\n}\n"
        "object AlphaCycle:BetaCycle\n{\n  set desc \"Alpha\"\n  set herdsize \"2:bad\"\n}\n"
        "object BetaCycle:AlphaCycle\n{\n  set walkspeed 4.5\n}\n"
        "object MidPredator:Carnivore\n{\n  set runspeed 22.0\n}\n"
        "object SubPredator:MidPredator\n{\n  set desc \"Sub\"\n  set herdsize \" 1:4\"\n  set weight \"100:200:150:250:90:180:140:240\"\n}\n";

    const auto dinoCat = DinopediaCatalog::buildFromSss(edgeSss);
    // Abstract templates Dinosaur/Herbivore/Carnivore must be excluded.
    pp::require(dinoCat.cards().size() == 5u, "dinopedia excludes abstract bases and keeps 5 objects");

    const auto* selfCard = dinoCat.find("SelfCycle");
    pp::require(selfCard != nullptr && selfCard->description == "Self loop" &&
                    !selfCard->weightLbs.valid,
                "self-cycle terminates cleanly and malformed weight stays invalid");

    const auto* alphaCard = dinoCat.find("AlphaCycle");
    pp::require(alphaCard != nullptr && alphaCard->walkSpeed == 4.5 &&
                    alphaCard->herdSizeMin == 0 && alphaCard->herdSizeMax == 0,
                "mutual cycle inherits safely and malformed herdsize stays default 0:0");

    const auto* subPred = dinoCat.find("SubPredator");
    pp::require(subPred != nullptr && subPred->isCarnivore && subPred->runSpeed == 22.0 &&
                    subPred->herdSizeMin == 0 && subPred->herdSizeMax == 0 &&
                    subPred->weightLbs.valid,
                "multi-level carnivore ancestor sets isCarnivore and rejects leading-space herdsize");

    // 3) Empty catalog / profile ScreenViewModel views.
    CareerFlow emptyFlow;
    CareerCatalog emptyCatalog;
    DinopediaCatalog emptyDinos;
    TrophyRoomGallery emptyGallery;

    const auto mainVm = buildMainMenuView(emptyFlow);
    pp::require(!mainVm.findAction("contracts")->enabled &&
                    !mainVm.findAction("trophy_room")->enabled &&
                    mainVm.findAction("dinopedia")->enabled,
                "empty MainMenu disables profile-gated actions");

    const auto profVm = buildProfileSelectView({}, "", "");
    pp::require(profVm.rows.empty() && !profVm.findAction("delete")->enabled &&
                    !profVm.findAction("continue")->enabled,
                "empty ProfileSelect has no rows and disables delete/continue");

    const auto contractVm = buildContractSelectView(emptyFlow, emptyCatalog, true);
    pp::require(contractVm.rows.empty() && !contractVm.findAction("loadout")->enabled &&
                    !contractVm.findAction("briefing")->enabled,
                "empty ContractSelect has no rows and disables loadout/briefing");

    const auto storeVm = buildLoadoutStoreView(emptyFlow, emptyCatalog);
    pp::require(storeVm.rows.empty() && !storeVm.findAction("briefing")->enabled,
                "empty LoadoutStore has no rows and disables briefing");

    const auto trophyVm = buildTrophyRoomView(emptyGallery);
    pp::require(trophyVm.rows.empty() && trophyVm.summaryLines[0] == "Trophies: 0",
                "empty TrophyRoom view renders 0 trophies");

    const auto emptyDinoVm = buildDinopediaView(emptyDinos);
    pp::require(emptyDinoVm.rows.empty() && emptyDinoVm.summaryLines[0] == "Entries: 0",
                "empty Dinopedia view renders 0 entries");

    const auto populatedDinoVm = buildDinopediaView(dinoCat);
    const auto* selfRow = populatedDinoVm.findRow("SelfCycle");
    pp::require(selfRow != nullptr && selfRow->value.empty(),
                "Dinopedia row omits value text when weightLbs is invalid");
    const auto* subRow = populatedDinoVm.findRow("SubPredator");
    pp::require(subRow != nullptr && subRow->badge == "Carnivore" &&
                    subRow->value == "90-250 lbs",
                "Dinopedia row formats carnivore badge and valid weight range");

    // 4) Out-of-range numlegs, out-of-range ColonPair herdsize, and empty object name safety.
    const std::string overflowSss =
        "object :Carnivore\n{\n  set desc \"Empty name\"\n}\n"
        "object OverflowDino:Herbivore\n{\n"
        "  set numlegs 999999999999\n"
        "  set herdsize 1:999999999999\n"
        "}\n"
        "object FloatOverflowDino:Herbivore\n{\n"
        "  set numlegs 1e20\n"
        "}\n";
    const auto overflowCat = DinopediaCatalog::buildFromSss(overflowSss);
    pp::require(overflowCat.cards().size() == 2u, "empty-name object excluded from Dinopedia");
    const auto* ovCard = overflowCat.find("OverflowDino");
    pp::require(ovCard != nullptr && ovCard->numLegs == 4 &&
                    ovCard->herdSizeMin == 0 && ovCard->herdSizeMax == 0,
                "out-of-range int64 numlegs and ColonPair herdsize fall back safely");
    const auto* fltCard = overflowCat.find("FloatOverflowDino");
    pp::require(fltCard != nullptr && fltCard->numLegs == 4,
                "out-of-range double numlegs falls back safely");
}

void testFlowTraceAndSessionBridgeEdgeCases() {
    using namespace pp::ui;

    // 1) ScreenFlowTrace empty, special-character, and newline escaping edge cases.
    ScreenFlowTrace trace;
    pp::require(trace.empty() && trace.size() == 0u && trace.failureCount() == 0u &&
                    trace.formatTranscript().empty(),
                "empty ScreenFlowTrace has zero counts and empty transcript");

    trace.record(ScreenId::MainMenu, ScreenId::MainMenu, "", "", true, "");
    trace.record(ScreenId::ProfileSelect, ScreenId::ProfileSelect,
                 "create\nnow", "Bob\r\nSmith", false, "bad\nline\rhere");
    trace.record(ScreenId::ContractSelect, ScreenId::HuntBriefing,
                 "briefing", "Mission 11 (Dawn)", true, "ok (ready)");

    pp::require(trace.size() == 3u && trace.failureCount() == 1u,
                "ScreenFlowTrace tracks size and failureCount");
    const std::string transcript = trace.formatTranscript();
    pp::require(transcript.find("0: mainmenu --[]--> mainmenu [OK]\n") != std::string::npos,
                "empty actionId/payload/message formats cleanly");
    pp::require(transcript.find("1: create_hunter --[create\\nnow(Bob\\r\\nSmith)]--> create_hunter [FAIL] bad\\nline\\rhere\n") != std::string::npos,
                "newlines and carriage returns escaped in transcript");
    pp::require(transcript.find("2: mission_select --[briefing(Mission 11 (Dawn))]--> missionstartdialog [OK] ok (ready)\n") != std::string::npos,
                "parentheses and spaces preserved in transcript");

    std::size_t lineCount = 0;
    for (const char ch : transcript) {
        if (ch == '\n') ++lineCount;
    }
    pp::require(lineCount == 3u, "transcript stays strictly one line per entry");

    trace.clear();
    pp::require(trace.empty() && trace.failureCount() == 0u && trace.formatTranscript().empty(),
                "clear resets ScreenFlowTrace");

    // 2) CareerSessionBridge::buildDescriptor edge cases.
    CareerFlow emptyFlow;
    pp::require(!CareerSessionBridge::buildDescriptor(emptyFlow).has_value(),
                "buildDescriptor returns nullopt without active briefing");

    HuntBriefingData minimalBriefing;
    minimalBriefing.hunterName = "UnarmedHunter";
    // Intentionally leave contractObjectName, contractDisplayName, mapName,
    // timeOfDay, equippedWeaponId, and equippedEquipmentIds empty.
    ContractEntry fallbackContract;
    fallbackContract.objectName = "MissionFallback";
    fallbackContract.displayName = "";
    fallbackContract.mapName = "cretaceous11.zon";
    fallbackContract.timeOfDay = "06:30";
    fallbackContract.winWeight = 2400;
    fallbackContract.isTrophyHunt = true;
    fallbackContract.isRandom = true;

    const HuntLaunchDescriptor fallbackDesc =
        CareerSessionBridge::buildDescriptor(minimalBriefing, &fallbackContract, nullptr);
    pp::require(fallbackDesc.isValid(), "descriptor valid after ContractEntry fallbacks");
    pp::require(fallbackDesc.contractObjectName == "MissionFallback" &&
                    fallbackDesc.contractDisplayName == "MissionFallback",
                "contractObjectName and contractDisplayName fall back to contract->objectName");
    pp::require(fallbackDesc.zoneName == "cretaceous11.zon" &&
                    fallbackDesc.timeOfDay == "06:30",
                "zoneName and timeOfDay fall back from ContractEntry");
    pp::require(fallbackDesc.weaponId.empty() && fallbackDesc.equippedEquipmentIds.empty(),
                "missing weapon and equipment remain empty");
    pp::require(fallbackDesc.winWeight == 2400 && fallbackDesc.isTrophyHunt &&
                    fallbackDesc.isRandom,
                "contract metadata propagated");
    pp::require(fallbackDesc.fov == 90 && fallbackDesc.autoReloadEnabled &&
                    fallbackDesc.hudEnabled,
                "default settings applied when settings pointer is null");

    // Named displayName fallback and explicit settings overrides.
    fallbackContract.displayName = "Dawn Hunt";
    SettingsSnapshot customSettings;
    customSettings.fov = 75;
    customSettings.autoReloadEnabled = false;
    customSettings.hudEnabled = false;
    const HuntLaunchDescriptor overrideDesc =
        CareerSessionBridge::buildDescriptor(minimalBriefing, &fallbackContract, &customSettings);
    pp::require(overrideDesc.contractDisplayName == "Dawn Hunt",
                "contractDisplayName falls back to non-empty contract->displayName");
    pp::require(overrideDesc.fov == 75 && !overrideDesc.autoReloadEnabled &&
                    !overrideDesc.hudEnabled,
                "settings overrides applied to HuntLaunchDescriptor");

    // Missing hunterName makes descriptor invalid even with contract fallbacks.
    minimalBriefing.hunterName.clear();
    const HuntLaunchDescriptor invalidDesc =
        CareerSessionBridge::buildDescriptor(minimalBriefing, &fallbackContract, nullptr);
    pp::require(!invalidDesc.isValid(), "descriptor invalid without hunterName");

    // Whitespace-only required fields make descriptor invalid.
    HuntLaunchDescriptor wsDesc;
    wsDesc.hunterName = "   \t";
    wsDesc.contractObjectName = "M1";
    wsDesc.zoneName = "z.zon";
    pp::require(!wsDesc.isValid(), "descriptor invalid with whitespace-only hunterName");
    wsDesc.hunterName = "Hunter";
    wsDesc.zoneName = "\r\n ";
    pp::require(!wsDesc.isValid(), "descriptor invalid with whitespace-only zoneName");

    // Bare briefing without ContractEntry falls back contractDisplayName to contractObjectName.
    HuntBriefingData bareBriefing;
    bareBriefing.hunterName = "SoloHunter";
    bareBriefing.contractObjectName = "MissionBare";
    bareBriefing.contractDisplayName.clear();
    bareBriefing.mapName = "cretaceous13.zon";
    const HuntLaunchDescriptor bareDesc =
        CareerSessionBridge::buildDescriptor(bareBriefing, nullptr, nullptr);
    pp::require(bareDesc.isValid() && bareDesc.contractDisplayName == "MissionBare",
                "bare briefing falls back contractDisplayName to contractObjectName");

    // Control characters (\0, \t, \x01, \x7F) are escaped in ScreenFlowTrace transcripts
    // while normal backslashes remain readable.
    std::string ctrlPayload("a\tb");
    ctrlPayload.push_back('\0');
    ctrlPayload.push_back('\x01');
    ctrlPayload.push_back('\x7F');
    trace.record(ScreenId::MainMenu, ScreenId::MainMenu, "ctrl_test", ctrlPayload, true, "C:\\path\\ok");
    const std::string ctrlTranscript = trace.formatTranscript();
    pp::require(ctrlTranscript.find("0: mainmenu --[ctrl_test(a\\tb\\0\\x01\\x7F)]--> mainmenu [OK] C:\\path\\ok\n") !=
                    std::string::npos,
                "control chars escaped in transcript while backslashes preserved");
}

void testSerializeSaveScriptAndKeyValidation() {
    using namespace pp::profile;

    // quoteScriptValue rejects quotes, CR, LF, and NUL.
    expectThrow([] { quoteScriptValue("a\"b"); }, "quoteScriptValue rejects embedded quote");
    expectThrow([] { quoteScriptValue("a\nb"); }, "quoteScriptValue rejects LF");
    expectThrow([] { quoteScriptValue("a\rb"); }, "quoteScriptValue rejects CR");
    expectThrow([] { quoteScriptValue(std::string_view("a\0b", 3u)); },
                "quoteScriptValue rejects NUL");
    pp::require(quoteScriptValue("ok value") == "\"ok value\"", "quoteScriptValue wraps valid text");

    // upsertSetRecord rejects empty, whitespace, CR/LF, and control chars in key.
    pp::SaveScript script;
    expectThrow([&] { upsertSetRecord(script, "", "1"); }, "upsertSetRecord rejects empty key");
    expectThrow([&] { upsertSetRecord(script, "bad key", "1"); }, "upsertSetRecord rejects space in key");
    expectThrow([&] { upsertSetRecord(script, "bad\tkey", "1"); }, "upsertSetRecord rejects tab in key");
    expectThrow([&] { upsertSetRecord(script, "bad\nkey", "1"); }, "upsertSetRecord rejects LF in key");
    upsertSetRecord(script, "valid_key", "42", false);
    pp::require(serializeSaveScript(script) == "set valid_key 42\r\n",
                "serializeSaveScript writes valid unquoted set entry");

    // serializeSaveScript rejects line injection in comments, unquoted args, and keys.
    pp::SaveScript badComment;
    pp::ScriptEntry c;
    c.kind = pp::ScriptKind::comment;
    c.comment = "-- ok\nset hacked 1";
    badComment.entries.push_back(c);
    expectThrow([&] { serializeSaveScript(badComment); },
                "serializeSaveScript rejects newline in comment");

    pp::SaveScript badUnquoted;
    pp::ScriptEntry u;
    u.kind = pp::ScriptKind::set;
    u.command = "set";
    u.args.push_back({"k", false});
    u.args.push_back({"1\r\nset evil 2", false});
    badUnquoted.entries.push_back(u);
    expectThrow([&] { serializeSaveScript(badUnquoted); },
                "serializeSaveScript rejects CRLF in unquoted set value");

    pp::SaveScript badBind;
    pp::ScriptEntry b;
    b.kind = pp::ScriptKind::bind;
    b.command = "bind";
    b.args.push_back({"w", false});
    b.args.push_back({"forward\nquit", false});
    b.args.push_back({"", true});
    badBind.entries.push_back(b);
    expectThrow([&] { serializeSaveScript(badBind); },
                "serializeSaveScript rejects LF in unquoted bind arg");
}

void testProfileAdapterRoundTripAndSaturation() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("adapter_roundtrip_sat");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    // 1) Credits and totalEarned outside int32 range saturate instead of wrapping.
    HunterProfileState big;
    big.name = "SatHunter";
    big.credits = static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::max()) + 50000LL;
    big.totalEarned = static_cast<std::int64_t>(std::numeric_limits<std::int32_t>::min()) - 123LL;
    big.trophies.push_back({"Tyrannosaurus Rex", "male", 14200, "cretaceous11.zon",
                            "Dawn|Patrol \"Alpha\"\r\nTest"});
    big.trophies.push_back({"Triceratops Horridus", "female", 9800, "cretaceous12.zon",
                            "Ridge Run"});
    big.trophies.push_back({"Deinonychus Antirrhopus", "", 320, "cretaceous13.zon",
                            "Canyon Sweep"});
    saveProfileState(store, big, true);

    const auto loadedBig = loadProfileState(store, "SatHunter");
    pp::require(loadedBig.has_value(), "SatHunter reloads");
    pp::require(loadedBig->credits == std::numeric_limits<std::int32_t>::max(),
                "credits above INT32_MAX saturates cleanly");
    pp::require(loadedBig->totalEarned == std::numeric_limits<std::int32_t>::min(),
                "totalEarned below INT32_MIN saturates cleanly");
    pp::require(loadedBig->trophies.size() == 3u, "all 3 trophies reload");
    pp::require(loadedBig->trophies[0].species == "Tyrannosaurus Rex" &&
                    loadedBig->trophies[0].missionName == "Dawn_Patrol _Alpha___Test",
                "multi-word species and sanitized mission label round-trip");
    pp::require(loadedBig->trophies[2].sex == "unknown",
                "empty trophy sex persists as unknown");

    // 2) Shrinking trophies prunes stale trophy_<i> entries from DinoPrefs.txt.
    HunterProfileState shrunk = *loadedBig;
    shrunk.trophies.resize(1u);
    saveProfileState(store, shrunk, true);
    const auto prefsAfterShrink = store.loadDinoPrefs("SatHunter");
    pp::require(prefsAfterShrink.has_value(), "DinoPrefs exists after shrink");
    pp::require(getLastSetValue(*prefsAfterShrink, "trophy_0").has_value(),
                "trophy_0 remains after shrink");
    pp::require(!getLastSetValue(*prefsAfterShrink, "trophy_1").has_value() &&
                    !getLastSetValue(*prefsAfterShrink, "trophy_2").has_value(),
                "stale trophy_1 and trophy_2 entries removed on shrink");

    // 3) Empty hunter_name in DinoPrefs.txt falls back to caller-supplied hunterName.
    pp::SaveScript emptyNamePrefs = *prefsAfterShrink;
    upsertSetRecord(emptyNamePrefs, "hunter_name", "", true);
    store.saveDinoPrefs("SatHunter", emptyNamePrefs);
    const auto fallbackLoaded = loadProfileState(store, "SatHunter");
    pp::require(fallbackLoaded.has_value() && fallbackLoaded->name == "SatHunter",
                "empty hunter_name falls back to profile directory name");

    // 4) Edge config.cfg cvar values (negative / out-of-range) round-trip verbatim.
    SettingsSnapshot edge;
    edge.lastHunter = "SatHunter";
    edge.hudEnabled = false;
    edge.ammoStringEnabled = false;
    edge.hudDepth = 999;
    edge.showWindEnabled = false;
    edge.scopeIndex = -3;
    edge.fov = -10;
    edge.autoReloadEnabled = false;

    GameConfig cfg = store.loadConfig();
    applySettingsSnapshot(cfg, edge);
    store.saveConfig(cfg);

    const SettingsSnapshot reloaded = toSettingsSnapshot(store.loadConfig());
    pp::require(reloaded.lastHunter == "SatHunter" &&
                    !reloaded.hudEnabled &&
                    !reloaded.ammoStringEnabled &&
                    reloaded.hudDepth == 999 &&
                    !reloaded.showWindEnabled &&
                    reloaded.scopeIndex == -3 &&
                    reloaded.fov == -10 &&
                    !reloaded.autoReloadEnabled,
                "edge config.cfg cvar values round-trip verbatim");

    edge.fov = 250;
    applySettingsSnapshot(cfg, edge);
    store.saveConfig(cfg);
    pp::require(toSettingsSnapshot(store.loadConfig()).fov == 250,
                "high cl_fov round-trips verbatim");
}

void testMenuControllerAllScreensWithoutProfile() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("no_profile_all_screens");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    CareerCatalog catalog;
    ContractEntry c;
    c.objectName = "Mission11";
    c.displayName = "First Hunt";
    c.mapName = "cretaceous11.zon";
    c.rewardCredits = 500;
    c.requiredBaseEpisode = 1;
    c.requiredSubEpisode = 1;
    catalog.contracts.push_back(c);

    StoreItem w;
    w.kind = StoreItem::Kind::Weapon;
    w.id = "TrankProj";
    w.displayName = "Tranq Pistol";
    w.price = 200;
    w.baseEpisode = 1;
    w.subEpisode = 1;
    catalog.weapons.push_back(w);

    MenuController ctrl(store, catalog);
    pp::require(!ctrl.flow().activeProfile().has_value(), "starts with no active profile");

    // Verify controller-reachable screens without an active profile.
    const ScreenViewModel mainVm = ctrl.buildCurrentView();
    pp::require(mainVm.screenId == ScreenId::MainMenu &&
                    !mainVm.screenKey.empty() && !mainVm.title.empty(),
                "MainMenu view valid without profile");
    const auto* contractsAction = mainVm.findAction("contracts");
    const auto* trophyAction = mainVm.findAction("trophy_room");
    pp::require(contractsAction != nullptr && !contractsAction->enabled &&
                    trophyAction != nullptr && !trophyAction->enabled,
                "MainMenu disables profile-gated actions without profile");
    pp::require(!ctrl.dispatchAction("contracts").ok, "cannot enter ContractSelect without profile");
    pp::require(!ctrl.dispatchAction("trophy_room").ok, "cannot enter TrophyRoom without profile");

    pp::require(ctrl.dispatchAction("profiles").ok, "ProfileSelect reachable without profile");
    const ScreenViewModel profileVm = ctrl.buildCurrentView();
    pp::require(profileVm.screenId == ScreenId::ProfileSelect &&
                    !profileVm.screenKey.empty() && !profileVm.title.empty() &&
                    profileVm.rows.empty(),
                "ProfileSelect view valid with no profiles");
    const auto* delAction = profileVm.findAction("delete");
    const auto* contAction = profileVm.findAction("continue");
    pp::require(delAction != nullptr && !delAction->enabled &&
                    contAction != nullptr && !contAction->enabled,
                "ProfileSelect disables delete/continue without active profile");
    pp::require(ctrl.dispatchAction("back").ok, "return to MainMenu from ProfileSelect");

    pp::require(ctrl.dispatchAction("dinopedia").ok, "Dinopedia reachable without profile");
    const ScreenViewModel dinoVm = ctrl.buildCurrentView();
    pp::require(dinoVm.screenId == ScreenId::Dinopedia &&
                    !dinoVm.screenKey.empty() && !dinoVm.title.empty() &&
                    dinoVm.rows.empty(),
                "Dinopedia view valid without profile or catalog");
    pp::require(ctrl.dispatchAction("main_menu").ok, "return to MainMenu from Dinopedia");

    pp::require(ctrl.dispatchAction("credits").ok, "Credits reachable without profile");
    const ScreenViewModel creditsVm = ctrl.buildCurrentView();
    pp::require(creditsVm.screenId == ScreenId::Credits &&
                    !creditsVm.screenKey.empty() && !creditsVm.title.empty(),
                "Credits view valid without profile");

    // Verify all direct ScreenViewModel builders handle an empty CareerFlow with no profile.
    const CareerFlow emptyFlow;
    const auto contractVm = buildContractSelectView(emptyFlow, catalog, true);
    pp::require(contractVm.screenId == ScreenId::ContractSelect &&
                    contractVm.rows.size() == 1u && contractVm.rows[0].locked,
                "ContractSelect locks contracts without profile when gated");

    const auto storeVm = buildLoadoutStoreView(emptyFlow, catalog);
    pp::require(storeVm.screenId == ScreenId::LoadoutStore &&
                    storeVm.rows.size() == 1u && !storeVm.rows[0].selected,
                "LoadoutStore lists items unselected without profile");

    const auto briefingVm = buildHuntBriefingView(emptyFlow);
    pp::require(briefingVm.screenId == ScreenId::HuntBriefing &&
                    !briefingVm.title.empty() && !briefingVm.summaryLines.empty(),
                "HuntBriefing valid without profile");

    const auto summaryVm = buildPostHuntSummaryView(emptyFlow);
    pp::require(summaryVm.screenId == ScreenId::PostHuntSummary &&
                    !summaryVm.title.empty() && !summaryVm.summaryLines.empty(),
                "PostHuntSummary valid without profile");

    const TrophyRoomGallery emptyGallery;
    const auto trophyVm = buildTrophyRoomView(emptyGallery);
    pp::require(trophyVm.screenId == ScreenId::TrophyRoom &&
                    trophyVm.rows.empty() && !trophyVm.summaryLines.empty(),
                "TrophyRoom valid without profile");

    const SettingsSnapshot defaults;
    const auto settingsVm = buildSettingsView(defaults);
    pp::require(settingsVm.screenKey == "settings" && settingsVm.rows.size() == 20u,
                "Settings view valid without profile");
}

void testStoreAssetAndTrophyExtremeEdgeCases() {
    using namespace pp::ui;

    // 1) StoreAsset normalization: whitespace, spaced "ssm:" prefix, trailing slash, whitespace-only refs.
    using namespace pp::ui::detail::store_assets;
    std::unordered_set<std::string> index;
    for (std::string_view s : {"  SSM: Models\\Weapons\\Rifle.ssm  ", "   ", "models/empty_base/"}) {
        const std::string norm = normalizeAssetKey(s);
        if (norm.empty()) continue;
        index.insert(norm);
        const std::string base = basenameLower(norm);
        if (!base.empty() && base != norm) {
            index.insert(base);
        }
    }

    StoreItem spacedItem;
    spacedItem.kind = StoreItem::Kind::Weapon;
    spacedItem.id = "SpacedRifle";
    spacedItem.ssmSource = "  ssm: models/weapons/rifle.ssm ";
    spacedItem.ssmName = "   ";

    StoreItem blankItem;
    blankItem.kind = StoreItem::Kind::Equipment;
    blankItem.id = "BlankEquip";
    blankItem.ssmSource = "   \t ";
    blankItem.ssmName = "\r\n";

    StoreItem trailingSlashItem;
    trailingSlashItem.kind = StoreItem::Kind::Weapon;
    trailingSlashItem.id = "TrailingSlash";
    trailingSlashItem.ssmSource = "other/dir/";

    StoreAssetReport report;
    for (const auto* item : {&spacedItem, &blankItem, &trailingSlashItem}) {
        StoreAssetCheck c = validateStoreItemAssets(*item, index);
        if (c.hasReference) ++report.referencedItems;
        if (c.sourceFound) ++report.matchedSourceCount;
        if (c.nameFound) ++report.matchedNameCount;
        report.checks.push_back(std::move(c));
    }
    const auto* spacedCheck = report.find("SpacedRifle");
    const auto* blankCheck = report.find("BlankEquip");
    const auto* slashCheck = report.find("TrailingSlash");
    pp::require(spacedCheck != nullptr && spacedCheck->hasReference &&
                    spacedCheck->sourceFound && spacedCheck->ok(),
                "store assets: whitespace and spaced ssm: prefix normalize and match");
    pp::require(blankCheck != nullptr && !blankCheck->hasReference && blankCheck->ok(),
                "store assets: whitespace-only references treated as absent and ok");
    pp::require(slashCheck != nullptr && slashCheck->hasReference &&
                    !slashCheck->sourceFound && !slashCheck->ok(),
                "store assets: trailing slash does not falsely match empty basename");
    pp::require(report.referencedItems == 2u && report.okCount() == 2u && report.missingCount() == 1u,
                "store assets: report counts match normalized checks");

    // 2) TrophyRoomGallery with extreme INT32_MIN / INT32_MAX weights.
    const std::vector<TrophyRecord> extreme = {
        {"Gastonia", "male", std::numeric_limits<std::int32_t>::min(), "z1.zon", "MinHunt"},
        {"Gastonia", "female", std::numeric_limits<std::int32_t>::max(), "z2.zon", "MaxHunt"},
        {"TRex", "male", std::numeric_limits<std::int32_t>::min(), "z3.zon", "MinRex"},
    };
    const TrophyRoomGallery g = TrophyRoomGallery::build(extreme);
    const auto sorted = g.sortedSigns(TrophySortOrder::WeightDescending);
    pp::require(sorted.size() == 3u &&
                    sorted[0]->trophy.weight == std::numeric_limits<std::int32_t>::max() &&
                    sorted[1]->slotIndex == 0u &&
                    sorted[2]->slotIndex == 2u,
                "trophy room: extreme int32 weights sort deterministically without overflow");
    const auto* bestGastonia = g.heaviestForSpecies("Gastonia");
    const auto* bestRex = g.heaviestForSpecies("TRex");
    pp::require(bestGastonia != nullptr && bestGastonia->slotIndex == 1u &&
                    bestGastonia->isPersonalBestForSpecies,
                "trophy room: INT32_MAX wins personal best for Gastonia");
    pp::require(bestRex != nullptr && bestRex->slotIndex == 2u &&
                    bestRex->isPersonalBestForSpecies,
                "trophy room: INT32_MIN still wins personal best when sole entry for species");
    pp::require(g.filter("Gastonia", {}, std::numeric_limits<std::int32_t>::min()).size() == 2u,
                "trophy room: filter with INT32_MIN includes extreme minimum weight");
}

void testTrophyAndScreenModelEmptyFieldEdgeCases() {
    using namespace pp::ui;

    // 1) TrophyRoomGallery card/export formatting with empty species, sex, mission, and zone.
    const std::vector<TrophyRecord> sparse = {
        {"", "", 500, "", ""},
    };
    const TrophyRoomGallery gallery = TrophyRoomGallery::build(sparse);
    const auto card = gallery.buildInfoCard(0);
    pp::require(card.has_value(), "empty trophy: card built");
    pp::require(card->title == "Unknown (Personal Best)",
                "empty trophy: card title uses Unknown without leading space");
    pp::require(card->sexLabel == "unknown",
                "empty trophy: empty sex defaults to unknown");
    const std::string text = gallery.exportInfoText();
    pp::require(text.find("Unknown (Personal Best)") != std::string::npos &&
                    text.find("Mission:") == std::string::npos &&
                    text.find("Zone:") == std::string::npos,
                "empty trophy: exportInfoText omits empty Mission/Zone lines");

    // 2) buildTrophyRoomView uses Unknown title and omits dangling " - " when missionLabel is empty.
    const ScreenViewModel trophyVm = buildTrophyRoomView(gallery);
    pp::require(trophyVm.rows.size() == 1u &&
                    trophyVm.rows[0].title == "Unknown" &&
                    trophyVm.rows[0].subtitle == "unknown",
                "empty trophy view: no dangling separator and Unknown title");

    // 3) buildPostHuntSummaryView defaults empty trophy sex and species.
    CareerFlow flow;
    HunterProfileState p;
    p.name = "SparseHunter";
    pp::require(flow.selectProfile(p).ok &&
                    flow.transitionTo(ScreenId::ContractSelect).ok,
                "empty summary: setup profile");
    CareerCatalog cat;
    ContractEntry c;
    c.objectName = "M1";
    c.displayName = "Sparse Hunt";
    c.mapName = "";
    c.rewardCredits = 100;
    c.requiredBaseEpisode = 1;
    c.requiredSubEpisode = 1;
    cat.contracts.push_back(c);
    pp::require(flow.selectContract(cat, "M1").ok &&
                    flow.enterHuntBriefing().ok,
                "empty summary: enter briefing with empty mapName");

    const ScreenViewModel briefVm = buildHuntBriefingView(flow);
    bool hasDanglingZone = false;
    for (const auto& line : briefVm.summaryLines) {
        if (line == "Zone: ") {
            hasDanglingZone = true;
        }
    }
    pp::require(!hasDanglingZone, "empty briefing: omits dangling Zone: line");

    pp::require(flow.transitionTo(ScreenId::Loading).ok &&
                    flow.transitionTo(ScreenId::InHunt).ok,
                "empty summary: enter InHunt");
    PostHuntOutcome outcome;
    outcome.succeeded = true;
    outcome.missionObjectName = "M1";
    outcome.prizeMoney = 100;
    outcome.trophy = TrophyRecord{"Gastonia", "", 1500, "", ""};
    pp::require(flow.finishHunt(outcome).ok, "empty summary: finishHunt");
    const ScreenViewModel summaryVm = buildPostHuntSummaryView(flow);
    pp::require(summaryVm.rows.size() == 1u &&
                    summaryVm.rows[0].subtitle == "unknown",
                "empty summary: empty trophy sex defaults to unknown");
}

void testCareerAndAdapterWhitespaceEdgeCases() {
    using namespace pp::profile;
    using namespace pp::ui;

    // 1) selectProfile rejects whitespace-only hunter names.
    CareerFlow flow;
    HunterProfileState blankName;
    blankName.name = "   \t ";
    pp::require(!flow.selectProfile(blankName).ok,
                "whitespace: selectProfile rejects whitespace-only name");

    // 2) finishHunt skips whitespace-only missionObjectName and trophy species.
    HunterProfileState valid;
    valid.name = "WsHunter";
    pp::require(flow.selectProfile(valid).ok, "whitespace: select valid profile");
    const std::string missionsText =
        "object Mission\n{\n}\n"
        "object Mission11:Mission\n{\n"
        "  set name \"Starter\"\n"
        "  set map \"cretaceous11.zon\"\n"
        "}\n";
    const auto catalog = CareerCatalog::build(
        pp::parseMissionScript(missionsText),
        pp::parseProjectileScript(""),
        pp::parseEquipmentScript(""));
    pp::require(flow.transitionTo(ScreenId::ContractSelect).ok &&
                    flow.selectContract(catalog, "Mission11").ok &&
                    flow.enterHuntBriefing().ok &&
                    flow.transitionTo(ScreenId::Loading).ok &&
                    flow.transitionTo(ScreenId::InHunt).ok,
                "whitespace: enter InHunt");
    PostHuntOutcome wsOutcome;
    wsOutcome.succeeded = true;
    wsOutcome.missionObjectName = " \t ";
    wsOutcome.prizeMoney = 50;
    wsOutcome.trophy = TrophyRecord{"   ", "male", 1000, "cretaceous11.zon", "Starter"};
    pp::require(flow.finishHunt(wsOutcome).ok, "whitespace: finishHunt succeeds");
    pp::require(flow.activeProfile()->completedMissions.empty(),
                "whitespace: whitespace-only missionObjectName not added to completedMissions");
    pp::require(flow.activeProfile()->trophies.empty(),
                "whitespace: whitespace-only trophy species skipped");

    // 3) joinCsv skips empty and whitespace-only items.
    const std::set<std::string> dirtySet = {"", "   ", "Alpha", "\t", "Beta"};
    pp::require(pp::profile::detail::joinCsv(dirtySet) == "Alpha,Beta",
                "whitespace: joinCsv skips empty and whitespace-only entries");

    // 4) parseTrophyEntry rejects whitespace-only species.
    pp::require(!pp::profile::detail::parseTrophyEntry("   |male|1200|m|n").has_value(),
                "whitespace: parseTrophyEntry rejects whitespace-only species");

    // 5) singleTokenOrDefault / toObservedTrophy fall back on whitespace-only values.
    const pp::TrophyObserved obs = toObservedTrophy(TrophyRecord{"  \t ", "   ", 900, "", ""}, 1);
    pp::require(obs.firstWord == "Unknown" && obs.secondWord == "unknown",
                "whitespace: toObservedTrophy falls back to Unknown/unknown");

    // 6) loadProfileState falls back to directory hunterName when hunter_name is whitespace-only.
    ScopedTempDir tmp("ws_profile_adapter");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    store.createProfile("RealHunter");
    pp::SaveScript prefs;
    upsertSetRecord(prefs, "hunter_name", "   ", true);
    store.saveDinoPrefs("RealHunter", prefs);
    const auto loaded = loadProfileState(store, "RealHunter");
    pp::require(loaded.has_value() && loaded->name == "RealHunter",
                "whitespace: loadProfileState falls back when hunter_name is whitespace-only");

    // 7) applySettingsSnapshot ignores whitespace-only lastHunter.
    GameConfig cfg;
    cfg.setLastHunter("KeepMe");
    SettingsSnapshot wsSettings;
    wsSettings.lastHunter = "  \t";
    applySettingsSnapshot(cfg, wsSettings);
    pp::require(cfg.lastHunter() == "KeepMe",
                "whitespace: applySettingsSnapshot ignores whitespace-only lastHunter");
}

void testMenuControllerWhitespaceEdgeCases() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("controller_ws_edges");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    const auto catalog = CareerCatalog::build(
        pp::parseMissionScript("object Mission\n{\n}\n"),
        pp::parseProjectileScript(""),
        pp::parseEquipmentScript(""));

    MenuController ctrl(store, catalog);

    const auto createRes = ctrl.createHunter("   ");
    pp::require(!createRes.ok && createRes.error == "hunter name must not be empty",
                "controller ws: createHunter rejects whitespace-only name cleanly");

    const auto selectRes = ctrl.selectHunter("  \t ");
    pp::require(!selectRes.ok && selectRes.error == "hunter name must not be empty",
                "controller ws: selectHunter rejects whitespace-only name cleanly");

    const auto deleteRes = ctrl.requestDeleteHunter("   ");
    pp::require(!deleteRes.ok && deleteRes.error == "hunter name must not be empty",
                "controller ws: requestDeleteHunter rejects whitespace-only name cleanly");

    ctrl.setTrophySpeciesFilter("Gastonia");
    pp::require(ctrl.trophySpeciesFilter() == "Gastonia", "controller ws: filter set");
    ctrl.setTrophySpeciesFilter("   \t ");
    pp::require(ctrl.trophySpeciesFilter().empty(),
                "controller ws: setTrophySpeciesFilter clears on whitespace-only input");

    pp::require(ctrl.createHunter("WsFilterHunter", true).ok, "controller ws: create hunter");
    pp::require(ctrl.dispatchAction("trophy_room").ok, "controller ws: enter TrophyRoom");
    pp::require(ctrl.dispatchAction("filter_species", "Gastonia").ok &&
                    ctrl.trophySpeciesFilter() == "Gastonia",
                "controller ws: dispatch filter_species sets filter");
    pp::require(ctrl.dispatchAction("filter_species", "  \t ").ok &&
                    ctrl.trophySpeciesFilter().empty() &&
                    ctrl.lastStatusMessage() == "Cleared trophy species filter",
                "controller ws: dispatch filter_species clears on whitespace-only payload");
}

void testTrophyAndDinopediaWhitespaceEdgeCases() {
    using namespace pp::ui;

    const std::vector<TrophyRecord> trophies = {
        {"Gastonia", "male", 1800, "cretaceous13.zon", "Mission 1"},
        {"TRex", "   ", 6200, "cretaceous13.zon", "   "},
        {"   ", "female", 900, "   ", "   "},
    };
    const TrophyRoomGallery gallery = TrophyRoomGallery::build(trophies);
    pp::require(gallery.filter("   ", " \t ").size() == 3u,
                "trophy ws: filter treats whitespace-only species and sex as unfiltered");
    pp::require(gallery.filter("Gastonia", "   ").size() == 1u,
                "trophy ws: filter ignores whitespace-only sex while applying species");
    pp::require(gallery.exportInfoText(TrophySortOrder::SlotIndex, "   \t ").find("Gastonia") != std::string::npos &&
                    gallery.exportInfoText(TrophySortOrder::SlotIndex, "   \t ").find("TRex") != std::string::npos,
                "trophy ws: exportInfoText treats whitespace-only speciesFilter as unfiltered");
    pp::require(gallery.signsForSpecies("   ").empty(),
                "trophy ws: signsForSpecies returns empty for whitespace-only species");
    pp::require(gallery.heaviestForSpecies("   ") == nullptr,
                "trophy ws: heaviestForSpecies returns nullptr for whitespace-only species");
    pp::require(gallery.findByActor("   ") == nullptr,
                "trophy ws: findByActor returns nullptr for whitespace-only actor");

    const auto* trexSign = gallery.findBySlot(1u);
    pp::require(trexSign != nullptr && trexSign->sexLabel == "unknown" &&
                    trexSign->missionLabel == "cretaceous13.zon",
                "trophy ws: whitespace-only sex/missionName fall back cleanly");
    const auto blankCard = gallery.buildInfoCard(2u);
    pp::require(blankCard.has_value() && blankCard->title.find("Unknown") == 0u,
                "trophy ws: whitespace-only species card title falls back to Unknown");
    const std::string blankText = blankCard->formatText();
    pp::require(blankText.find("Mission:") == std::string::npos &&
                    blankText.find("Zone:") == std::string::npos,
                "trophy ws: whitespace-only mission/zone lines omitted from info card");

    const std::string dinoSss =
        "object :Herbivore\n{\n  set desc \"blank\"\n}\n"
        "object Gastonia:Herbivore\n{\n  set desc \"Armored\"\n}\n";
    const DinopediaCatalog dinoCat = DinopediaCatalog::buildFromSss(dinoSss);
    pp::require(dinoCat.cards().size() == 1u && dinoCat.cards()[0].speciesName == "Gastonia",
                "dinopedia ws: whitespace-only species object skipped");
    pp::require(dinoCat.find("   \t ") == nullptr && dinoCat.find("gastonia") != nullptr,
                "dinopedia ws: find rejects whitespace-only query and matches case-insensitively");
}

void testScreenModelsWhitespaceAndCorruptTrophies() {
    using namespace pp::profile;
    using namespace pp::ui;

    // 1) buildProfileSelectView treats whitespace-only activeName/lastHunter as unset.
    const auto profVm = buildProfileSelectView({"Alice", "Bob"}, "   ", "\t ");
    bool hasLastSummary = false;
    for (const auto& line : profVm.summaryLines) {
        if (line.find("Last hunter:") != std::string::npos) {
            hasLastSummary = true;
        }
    }
    pp::require(!hasLastSummary &&
                    !profVm.findAction("delete")->enabled &&
                    !profVm.findAction("continue")->enabled,
                "screen ws: buildProfileSelectView ignores whitespace-only activeName/lastHunter");

    // 2) buildContractSelectView & buildLoadoutStoreView fall back on whitespace-only display names.
    CareerCatalog cat;
    ContractEntry c;
    c.objectName = "M11";
    c.displayName = "   ";
    c.mapName = "cretaceous11.zon";
    c.rewardCredits = 200;
    c.requiredBaseEpisode = 1;
    c.requiredSubEpisode = 1;
    cat.contracts.push_back(c);

    StoreItem w;
    w.kind = StoreItem::Kind::Weapon;
    w.id = "TrankProj";
    w.displayName = "  \t ";
    w.price = 100;
    w.baseEpisode = 1;
    w.subEpisode = 1;
    cat.weapons.push_back(w);

    CareerFlow flow;
    HunterProfileState hp;
    hp.name = "VmWsHunter";
    hp.credits = 500;
    hp.equippedWeaponId = "   ";
    pp::require(flow.selectProfile(hp).ok &&
                    flow.transitionTo(ScreenId::ContractSelect).ok &&
                    flow.selectContract(cat, "M11").ok,
                "screen ws: setup flow");

    const auto contractVm = buildContractSelectView(flow, cat, true);
    pp::require(contractVm.rows.size() == 1u && contractVm.rows[0].title == "M11",
                "screen ws: buildContractSelectView falls back on whitespace-only displayName");

    const auto loadoutVm = buildLoadoutStoreView(flow, cat);
    pp::require(loadoutVm.rows.size() == 1u && loadoutVm.rows[0].title == "TrankProj",
                "screen ws: buildLoadoutStoreView falls back on whitespace-only displayName");
    bool hasWeaponNone = false;
    for (const auto& line : loadoutVm.summaryLines) {
        if (line == "Equipped weapon: None") {
            hasWeaponNone = true;
        }
    }
    pp::require(hasWeaponNone,
                "screen ws: buildLoadoutStoreView shows None for whitespace-only equippedWeaponId");

    // 3) buildHuntBriefingView omits whitespace-only fields and uses fallbacks.
    pp::require(flow.enterHuntBriefing().ok, "screen ws: enter briefing");
    CareerCatalog wsCat = cat;
    wsCat.contracts[0].mapName = "   ";
    wsCat.contracts[0].timeOfDay = "\t";
    wsCat.contracts[0].description = "   ";
    CareerFlow wsFlow;
    pp::require(wsFlow.selectProfile(hp).ok &&
                    wsFlow.transitionTo(ScreenId::ContractSelect).ok &&
                    wsFlow.selectContract(wsCat, "M11").ok &&
                    wsFlow.enterHuntBriefing().ok,
                "screen ws: enter ws briefing");
    const auto briefVm = buildHuntBriefingView(wsFlow);
    pp::require(briefVm.title == "Hunt Briefing",
                "screen ws: buildHuntBriefingView falls back on whitespace-only contractDisplayName");
    for (const auto& line : briefVm.summaryLines) {
        pp::require(line.rfind("Zone:", 0) != 0 &&
                        line.rfind("Time:", 0) != 0 &&
                        line != "   ",
                    "screen ws: buildHuntBriefingView omits whitespace-only Zone/Time/description");
    }
    pp::require(briefVm.findRow("weapon") != nullptr &&
                    briefVm.findRow("weapon")->title == "None",
                "screen ws: buildHuntBriefingView shows None for whitespace-only equippedWeaponId");

    // 4) buildPostHuntSummaryView omits whitespace-only mission and defaults whitespace trophy fields.
    pp::require(wsFlow.transitionTo(ScreenId::Loading).ok &&
                    wsFlow.transitionTo(ScreenId::InHunt).ok,
                "screen ws: enter InHunt");
    PostHuntOutcome out;
    out.succeeded = true;
    out.missionObjectName = "   ";
    out.prizeMoney = 200;
    out.trophy = TrophyRecord{"   ", "\t", 1200, "   ", "   "};
    pp::require(wsFlow.finishHunt(out).ok, "screen ws: finishHunt");
    const auto summaryVm = buildPostHuntSummaryView(wsFlow);
    for (const auto& line : summaryVm.summaryLines) {
        pp::require(line.rfind("Mission:", 0) != 0,
                    "screen ws: buildPostHuntSummaryView omits whitespace-only Mission line");
    }

    // 5) buildTrophyRoomView treats whitespace-only speciesFilter as unfiltered.
    const TrophyRoomGallery gallery = TrophyRoomGallery::build({
        {"   ", "   ", 900, "   ", "   "},
        {"Gastonia", "male", 1800, "cretaceous11.zon", "M11"},
    });
    const auto trophyVm = buildTrophyRoomView(gallery, TrophySortOrder::SlotIndex, "   \t ");
    pp::require(trophyVm.rows.size() == 2u &&
                    trophyVm.rows[0].title == "Unknown" &&
                    trophyVm.rows[0].subtitle == "unknown" &&
                    !trophyVm.findAction("clear_filter")->enabled,
                "screen ws: buildTrophyRoomView ignores whitespace-only filter and falls back cleanly");
    for (const auto& line : trophyVm.summaryLines) {
        pp::require(line.rfind("Filter:", 0) != 0 && line.rfind("Showing:", 0) != 0,
                    "screen ws: buildTrophyRoomView omits Filter/Showing lines when filter is whitespace-only");
    }

    // 6) buildSettingsView omits whitespace-only lastHunter.
    SettingsSnapshot snap;
    snap.lastHunter = "   ";
    const auto settingsVm = buildSettingsView(snap);
    pp::require(settingsVm.summaryLines.empty(),
                "screen ws: buildSettingsView omits whitespace-only lastHunter");

    // 7) SandboxProfileStore missing/truncated/corrupted trophies.txt while DinoPrefs.txt is valid.
    ScopedTempDir tmp("corrupt_trophies_synth");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    HunterProfileState saved;
    saved.name = "SafeHunter";
    saved.credits = 420;
    saved.trophies.push_back({"Gastonia", "male", 1500, "cretaceous11.zon", "M11"});
    saveProfileState(store, saved, true);

    const auto trophiesPath = root.resolveNested({"profiles", "SafeHunter", kTrophiesFileName});
    pp::require(root.removeFileIfExists(trophiesPath), "synth trophies: delete trophies.txt");
    pp::require(!store.loadTrophies("SafeHunter").has_value(),
                "synth trophies: missing returns nullopt");
    const auto reloadedMissing = loadProfileState(store, "SafeHunter");
    pp::require(reloadedMissing.has_value() && reloadedMissing->credits == 420 &&
                    reloadedMissing->trophies.size() == 1u,
                "synth trophies: valid DinoPrefs still loads when trophies.txt is missing");

    root.writeTextFileAtomic(trophiesPath, "1 0 0\r\n");
    const auto truncDoc = store.loadTrophies("SafeHunter");
    pp::require(truncDoc.has_value() && truncDoc->status == pp::TrophyStatus::unsupported &&
                    !truncDoc->observed.has_value() && truncDoc->rawLines.size() == 1u,
                "synth trophies: truncated returns unsupported");

    root.writeTextFileAtomic(trophiesPath,
                             "1 0 0\r\n"
                             "1 Gastonia male notanint 0 0 0 0 0 0 0 0\r\n"
                             "0\r\n\r\n0\r\n\r\n");
    const auto badDoc = store.loadTrophies("SafeHunter");
    pp::require(badDoc.has_value() && badDoc->status == pp::TrophyStatus::unsupported &&
                    !badDoc->observed.has_value(),
                "synth trophies: non-integer row value returns unsupported");
}

void testSandboxAndStoreAssetsWhitespaceAndCorruptEp() {
    using namespace pp::profile;
    using namespace pp::ui;

    // 1) SandboxRoot rejects whitespace-only paths.
    expectThrow([] { SandboxRoot::fromPath("   \t "); },
                "sandbox ws: whitespace-only sandbox path must fail");

    // 2) GameConfig::setLastHunter normalizes whitespace-only values to empty.
    GameConfig cfg;
    cfg.setLastHunter("HunterOne");
    pp::require(cfg.lastHunter() == "HunterOne", "config ws: valid last_hunter preserved");
    cfg.setLastHunter("   \t ");
    pp::require(cfg.lastHunter().empty(), "config ws: whitespace-only last_hunter normalized to empty");

    // 3) serializeTrophyObserved rejects whitespace-only / multi-token words and line breaks.
    pp::TrophyObserved obs;
    obs.header = {1, 0, 0};
    obs.rowPrefix = 1;
    obs.firstWord = "   ";
    obs.secondWord = "Male";
    expectThrow([&] { (void)serializeTrophyObserved(obs); },
                "trophy ws: whitespace-only firstWord must fail");
    obs.firstWord = "T Rex";
    expectThrow([&] { (void)serializeTrophyObserved(obs); },
                "trophy ws: space in firstWord must fail");
    obs.firstWord = "TRex";
    obs.secondWord = "Male\nBad";
    expectThrow([&] { (void)serializeTrophyObserved(obs); },
                "trophy ws: newline in secondWord must fail");
    obs.secondWord = "Male";
    obs.subsequentLines = {"0", "bad\nline", "0", ""};
    expectThrow([&] { (void)serializeTrophyObserved(obs); },
                "trophy ws: newline in subsequentLines must fail");
    obs.subsequentLines = {"0", "", "0", ""};
    pp::require(!serializeTrophyObserved(obs).empty(),
                "trophy ws: valid observed trophy serializes cleanly");

    // 4) store_assets treats bare "ssm:" / "ssm:   " as empty (no reference).
    {
        StoreItem item;
        item.id = "BarePrefix";
        item.ssmSource = "ssm:";
        item.ssmName = "SSM:   ";
        const std::unordered_set<std::string> emptyIndex;
        const auto check = validateStoreItemAssets(item, emptyIndex);
        pp::require(!check.hasReference && check.ok(),
                    "store_assets ws: bare ssm: prefix treated as empty reference");
    }

    // 5) SandboxProfileStore missing / invalid-token / multi-line ep*.dat with valid DinoPrefs.txt.
    ScopedTempDir tmp("corrupt_ep_synth");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    HunterProfileState saved;
    saved.name = "EpSafe";
    saved.credits = 510;
    saved.unlockedEpisode = EpisodeRank{1, 2};
    saveProfileState(store, saved, true);

    const auto ep12Path = root.resolveNested({"profiles", "EpSafe", "ep12.dat"});
    pp::require(!store.loadEpisodeMarker("EpSafe", 1, 2).has_value(),
                "synth ep: missing ep12.dat returns nullopt");

    root.writeTextFileAtomic(ep12Path, "A1B2C\r\n");
    expectThrow([&] { (void)store.loadEpisodeMarker("EpSafe", 1, 2); },
                "synth ep: alphanumeric ep12.dat token throws");

    root.writeTextFileAtomic(ep12Path, "AbCdE\r\nExtra\r\n");
    expectThrow([&] { (void)store.loadEpisodeMarker("EpSafe", 1, 2); },
                "synth ep: multi-line ep12.dat throws");

    const auto reloaded = loadProfileState(store, "EpSafe");
    pp::require(reloaded.has_value() && reloaded->credits == 510 &&
                    reloaded->unlockedEpisode == EpisodeRank{1, 2},
                "synth ep: valid DinoPrefs still loads when ep12.dat is corrupt");
}

void testProfilesStrayEntriesAndEpisodeBasenames() {
    using namespace pp::profile;

    // 1) Stray non-directory files in profiles/ and empty vs populated deleteProfile.
    ScopedTempDir tmp("profiles_stray_synth");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    pp::require(store.listProfiles().empty(), "profiles stray: missing profiles dir returns empty");
    pp::require(!store.deleteProfile("NoSuchHunter"), "profiles stray: delete missing returns false");

    const auto strayPath = root.resolveNested({"profiles", "readme.txt"});
    root.writeTextFileAtomic(strayPath, "stray\r\n");
    store.createProfile("EmptyHunter");
    store.createProfile("PopulatedHunter");
    pp::SaveScript prefs;
    upsertSetRecord(prefs, "hunter_name", "PopulatedHunter", true);
    store.saveDinoPrefs("PopulatedHunter", prefs);

    const auto profiles = store.listProfiles();
    pp::require(profiles.size() == 2u &&
                    profiles[0] == "EmptyHunter" &&
                    profiles[1] == "PopulatedHunter",
                "profiles stray: listProfiles skips stray file and sorts directories");
    pp::require(!store.deleteProfile("readme.txt"),
                "profiles stray: deleteProfile refuses regular file");
    pp::require(root.readTextFileIfExists(strayPath).has_value(),
                "profiles stray: regular file remains after deleteProfile");
    pp::require(store.deleteProfile("EmptyHunter"),
                "profiles stray: deleteProfile removes empty profile directory");
    pp::require(store.deleteProfile("PopulatedHunter"),
                "profiles stray: deleteProfile removes populated profile directory");
    pp::require(store.listProfiles().empty(),
                "profiles stray: only stray file remains so listProfiles is empty");

    // 2) profiles as a regular file instead of a directory returns empty without throwing.
    ScopedTempDir fileTmp("profiles_is_file");
    const auto fileRoot = SandboxRoot::fromPath(fileTmp.dir);
    SandboxProfileStore fileStore(fileRoot);
    fileRoot.writeTextFileAtomic(fileRoot.resolveChild("profiles"), "not a dir\r\n");
    pp::require(fileStore.listProfiles().empty(),
                "profiles stray: listProfiles returns empty when profiles is a regular file");

    // 3) Episode basename validation: uppercase, out-of-range, wrong extension, extra suffix.
    SandboxRoot::validateEpisodeBasename("ep11.dat");
    SandboxRoot::validateEpisodeBasename("ep43.dat");
    expectThrow([] { SandboxRoot::validateEpisodeBasename("EP11.dat"); },
                "ep basename: uppercase EP11.dat rejected");
    expectThrow([] { SandboxRoot::validateEpisodeBasename("Ep12.dat"); },
                "ep basename: mixed-case Ep12.dat rejected");
    expectThrow([] { SandboxRoot::validateEpisodeBasename("ep01.dat"); },
                "ep basename: ep01.dat rejected");
    expectThrow([] { SandboxRoot::validateEpisodeBasename("ep51.dat"); },
                "ep basename: ep51.dat rejected");
    expectThrow([] { SandboxRoot::validateEpisodeBasename("ep10.dat"); },
                "ep basename: ep10.dat rejected");
    expectThrow([] { SandboxRoot::validateEpisodeBasename("ep14.dat"); },
                "ep basename: ep14.dat rejected");
    expectThrow([] { SandboxRoot::validateEpisodeBasename("ep11.txt"); },
                "ep basename: ep11.txt rejected");
    expectThrow([] { SandboxRoot::validateEpisodeBasename("ep11.dat.bak"); },
                "ep basename: ep11.dat.bak rejected");

    // 4) serializeEpisodeMarker rejects invalid digits and non-letter/wrong-length tokens.
    pp::EpisodeMarker marker;
    marker.firstDigit = 1;
    marker.secondDigit = 1;
    marker.token = "AbCdE";
    pp::require(serializeEpisodeMarker(marker) == "AbCdE\r\n",
                "ep marker: valid 5-letter token serializes with CRLF");
    marker.firstDigit = 0;
    expectThrow([&] { (void)serializeEpisodeMarker(marker); },
                "ep marker: firstDigit 0 rejected");
    marker.firstDigit = 5;
    expectThrow([&] { (void)serializeEpisodeMarker(marker); },
                "ep marker: firstDigit 5 rejected");
    marker.firstDigit = 1;
    marker.secondDigit = 4;
    expectThrow([&] { (void)serializeEpisodeMarker(marker); },
                "ep marker: secondDigit 4 rejected");
    marker.secondDigit = 2;
    marker.token = "ABCD";
    expectThrow([&] { (void)serializeEpisodeMarker(marker); },
                "ep marker: 4-char token rejected");
    marker.token = "AB1DE";
    expectThrow([&] { (void)serializeEpisodeMarker(marker); },
                "ep marker: digit in token rejected");
    marker.token = "AB DE";
    expectThrow([&] { (void)serializeEpisodeMarker(marker); },
                "ep marker: space in token rejected");
}

void testSandboxValidateComponentAndAtomicWrite() {
    using namespace pp::profile;

    // 1) 64 vs 65 byte component names.
    const std::string len64(64u, 'a');
    const std::string len65(65u, 'a');
    SandboxRoot::validateComponent(len64);
    expectThrow([&] { SandboxRoot::validateComponent(len65); },
                "validateComponent: 65-byte name rejected");

    // 2) Trailing space / trailing dot.
    expectThrow([] { SandboxRoot::validateComponent("hunter "); },
                "validateComponent: trailing space rejected");
    expectThrow([] { SandboxRoot::validateComponent("hunter."); },
                "validateComponent: trailing dot rejected");

    // 3) Windows reserved device names with extensions and spaces before extension.
    expectThrow([] { SandboxRoot::validateComponent("CON.txt"); },
                "validateComponent: CON.txt rejected");
    expectThrow([] { SandboxRoot::validateComponent("prn.dat"); },
                "validateComponent: prn.dat rejected");
    expectThrow([] { SandboxRoot::validateComponent("AUX.cfg"); },
                "validateComponent: AUX.cfg rejected");
    expectThrow([] { SandboxRoot::validateComponent("nul.log"); },
                "validateComponent: nul.log rejected");
    expectThrow([] { SandboxRoot::validateComponent("COM9.txt"); },
                "validateComponent: COM9.txt rejected");
    expectThrow([] { SandboxRoot::validateComponent("LPT1.bin"); },
                "validateComponent: LPT1.bin rejected");
    expectThrow([] { SandboxRoot::validateComponent("CON .txt"); },
                "validateComponent: CON .txt rejected");
    expectThrow([] { SandboxRoot::validateComponent("nul  .dat"); },
                "validateComponent: nul  .dat rejected");
    SandboxRoot::validateComponent("CON1.txt");
    SandboxRoot::validateComponent("AUX_save");
    SandboxRoot::validateComponent("COM10.txt");

    // 4) writeTextFileAtomic replacing an existing file with CRLF content.
    ScopedTempDir tmp("atomic_write_synth");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const auto filePath = root.resolveNested({"sub", "notes.txt"});
    root.writeTextFileAtomic(filePath, "first line\n");
    pp::require(root.readTextFile(filePath) == "first line\n",
                "atomic write: initial file content written");

    const std::string crlfContent = "alpha\r\nbeta\r\ngamma\r\n";
    root.writeTextFileAtomic(filePath, crlfContent);
    pp::require(root.readTextFile(filePath) == crlfContent,
                "atomic write: replaced existing file with exact CRLF bytes");

    const auto leftoverTmp = root.resolveNested({"sub", "notes.txt.tmp"});
    pp::require(!root.readTextFileIfExists(leftoverTmp).has_value(),
                "atomic write: no leftover .tmp sibling");

    // 5) writeTextFileAtomic refuses existing directory and sandbox root.
    const auto emptyDir = root.resolveChild("empty_dir");
    root.ensureDirectoryExists(emptyDir);
    expectThrow([&] { root.writeTextFileAtomic(emptyDir, "should fail\r\n"); },
                "atomic write: refuses existing empty directory");
    std::error_code ec;
    pp::require(std::filesystem::is_directory(emptyDir, ec) && !ec,
                "atomic write: empty directory preserved after refusal");
    expectThrow([&] { root.writeTextFileAtomic(root.path(), "should fail\r\n"); },
                "atomic write: refuses sandbox root directory");

    // 6) writeTextFileAtomic fails cleanly when parent path is a regular file.
    const auto parentAsFile = root.resolveChild("not_a_dir");
    root.writeTextFileAtomic(parentAsFile, "blocker\r\n");
    expectThrow([&] { root.writeTextFileAtomic(parentAsFile / "child.txt", "nope\r\n"); },
                "atomic write: refuses target under regular file parent");

    // 7) removeFileIfExists refuses directories and removes regular files.
    pp::require(!root.removeFileIfExists(root.resolveChild("does_not_exist.txt")),
                "removeFileIfExists: missing file returns false");
    pp::require(!root.removeFileIfExists(emptyDir),
                "removeFileIfExists: empty directory returns false");
    pp::require(std::filesystem::is_directory(emptyDir, ec) && !ec,
                "removeFileIfExists: empty directory still exists");
    pp::require(root.removeFileIfExists(filePath),
                "removeFileIfExists: existing regular file returns true");
    pp::require(!root.readTextFileIfExists(filePath).has_value(),
                "removeFileIfExists: regular file removed");

    // 8) readTextFile / readTextFileIfExists refuse existing directories, and
    //    SandboxRoot::fromPath rejects Win32 device / reserved extended-length paths.
    expectThrow([&] { (void)root.readTextFile(emptyDir); },
                "readTextFile: refuses existing directory");
    expectThrow([&] { (void)root.readTextFileIfExists(emptyDir); },
                "readTextFileIfExists: refuses existing directory");
    expectThrow([&] { (void)root.readTextFile(root.path()); },
                "readTextFile: refuses sandbox root directory");
    expectThrow([] { SandboxRoot::fromPath("\\\\.\\PhysicalDrive0"); },
                "fromPath: rejects Win32 device namespace");
    expectThrow([] { SandboxRoot::fromPath("\\\\?\\GLOBALROOT\\Device\\Harddisk0\\DR0"); },
                "fromPath: rejects extended-length GLOBALROOT");
    expectThrow([] { SandboxRoot::fromPath("\\\\?\\Volume{00000000-0000-0000-0000-000000000000}\\"); },
                "fromPath: rejects extended-length Volume path");
    expectThrow([] { SandboxRoot::fromPath("\\\\?\\"); },
                "fromPath: rejects bare extended-length prefix");
    expectThrow([] { SandboxRoot::fromPath("\\\\."); },
                "fromPath: rejects bare Win32 device prefix");
}

void testSandboxSizeLimitsAndSerializationBounds() {
    using namespace pp::profile;

    ScopedTempDir tmp("size_limits");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const auto target = root.resolveChild("max_save.txt");
    const auto tmpSibling = root.resolveChild("max_save.txt.tmp");

    // 1) Exact kMaxSaveInputBytes (1 MiB) write & read round-trip succeeds.
    const std::string exactMax(pp::kMaxSaveInputBytes, 'X');
    root.writeTextFileAtomic(target, exactMax);
    const std::string readBack = root.readTextFile(target);
    pp::require(readBack.size() == pp::kMaxSaveInputBytes && readBack == exactMax,
                "size limits: exact 1 MiB write/read round-trips");
    pp::require(!root.readTextFileIfExists(tmpSibling).has_value(),
                "size limits: no .tmp sibling after exact 1 MiB write");

    // 2) kMaxSaveInputBytes + 1 write is rejected without modifying existing file or leaving .tmp.
    const std::string overMax(pp::kMaxSaveInputBytes + 1u, 'Y');
    expectThrow([&] { root.writeTextFileAtomic(target, overMax); },
                "size limits: writeTextFileAtomic rejects 1 MiB + 1 bytes");
    pp::require(root.readTextFile(target) == exactMax,
                "size limits: existing 1 MiB file preserved after oversized write rejection");
    pp::require(!root.readTextFileIfExists(tmpSibling).has_value(),
                "size limits: no .tmp sibling after oversized write rejection");

    // 3) readTextFile / readTextFileIfExists reject a file on disk exceeding 1 MiB.
    const auto bigFile = root.resolveChild("too_big.txt");
    {
        std::ofstream out(bigFile, std::ios::binary | std::ios::trunc);
        pp::require(static_cast<bool>(out), "size limits: create oversized file on disk");
        out.write(overMax.data(), static_cast<std::streamsize>(overMax.size()));
    }
    expectThrow([&] { (void)root.readTextFile(bigFile); },
                "size limits: readTextFile rejects 1 MiB + 1 file");
    expectThrow([&] { (void)root.readTextFileIfExists(bigFile); },
                "size limits: readTextFileIfExists rejects 1 MiB + 1 file");

    // 4) serializeSaveScript rejects empty keys on set/bind/layout.
    {
        pp::SaveScript s;
        pp::ScriptEntry e;
        e.kind = pp::ScriptKind::set;
        e.args.push_back({"", false});
        e.args.push_back({"1", false});
        s.entries.push_back(std::move(e));
        expectThrow([&] { (void)serializeSaveScript(s); },
                    "serializeSaveScript: rejects empty set key");
    }
    {
        pp::SaveScript s;
        pp::ScriptEntry e;
        e.kind = pp::ScriptKind::bind;
        e.args.push_back({"", false});
        e.args.push_back({"+fire", true});
        e.args.push_back({"-fire", true});
        s.entries.push_back(std::move(e));
        expectThrow([&] { (void)serializeSaveScript(s); },
                    "serializeSaveScript: rejects empty bind key");
    }
    {
        pp::SaveScript s;
        pp::ScriptEntry e;
        e.kind = pp::ScriptKind::layout;
        e.args.push_back({"", false});
        e.args.push_back({"a", false});
        e.args.push_back({"b", false});
        s.entries.push_back(std::move(e));
        expectThrow([&] { (void)serializeSaveScript(s); },
                    "serializeSaveScript: rejects empty layout key");
    }

    // 5) serializeSaveScript rejects output exceeding kMaxSaveInputBytes.
    {
        pp::SaveScript s;
        pp::ScriptEntry e;
        e.kind = pp::ScriptKind::comment;
        e.comment = "-- " + std::string(pp::kMaxSaveInputBytes, 'c');
        s.entries.push_back(std::move(e));
        expectThrow([&] { (void)serializeSaveScript(s); },
                    "serializeSaveScript: rejects output exceeding 1 MiB");
    }
}

void testTrophyBoundsAdapterAndControllerErrorPaths() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::profile::serializeTrophyObserved;
    using pp::ui::CareerCatalog;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;
    using pp::ui::ScreenFlowTrace;
    using pp::ui::TrophyRecord;

    // 1) serializeTrophyObserved enforces kMaxSaveInputBytes across firstWord, secondWord, subsequentLines.
    {
        pp::TrophyObserved obs;
        obs.header = {1, 0, 0};
        obs.rowPrefix = 1;
        obs.firstWord = std::string(pp::kMaxSaveInputBytes + 1u, 'A');
        obs.secondWord = "male";
        obs.rowValues = {100, 0, 0, 0, 0, 0, 0, 0, 0};
        expectThrow([&] { (void)serializeTrophyObserved(obs); },
                    "serializeTrophyObserved: rejects oversized firstWord");
    }
    {
        pp::TrophyObserved obs;
        obs.header = {1, 0, 0};
        obs.rowPrefix = 1;
        obs.firstWord = "TRex";
        obs.secondWord = std::string(pp::kMaxSaveInputBytes, 'B');
        obs.rowValues = {100, 0, 0, 0, 0, 0, 0, 0, 0};
        expectThrow([&] { (void)serializeTrophyObserved(obs); },
                    "serializeTrophyObserved: rejects oversized secondWord");
    }
    {
        pp::TrophyObserved obs;
        obs.header = {1, 0, 0};
        obs.rowPrefix = 1;
        obs.firstWord = "TRex";
        obs.secondWord = "male";
        obs.rowValues = {100, 0, 0, 0, 0, 0, 0, 0, 0};
        obs.subsequentLines = {std::string(pp::kMaxSaveInputBytes, 'Z'), "", "0", ""};
        expectThrow([&] { (void)serializeTrophyObserved(obs); },
                    "serializeTrophyObserved: rejects oversized subsequentLines");
    }

    // 2) profile_adapter normalizes whitespace-only trophy sex to "unknown" and equipped_weapon to "".
    {
        ScopedTempDir tmp("adapter_whitespace_norm");
        const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
        const SandboxProfileStore store(root);

        HunterProfileState state;
        state.name = "NormHunter";
        state.equippedWeaponId = "   \t  ";
        state.trophies.push_back(TrophyRecord{"TRex", "   \t ", 5000, "map1", "m1"});
        pp::profile::saveProfileState(store, state, true);

        const auto loaded = pp::profile::loadProfileState(store, "NormHunter");
        pp::require(loaded.has_value(), "adapter norm: loaded profile");
        pp::require(loaded->equippedWeaponId.empty(),
                    "adapter norm: whitespace-only equipped_weapon normalizes to empty");
        pp::require(loaded->trophies.size() == 1u && loaded->trophies[0].sex == "unknown",
                    "adapter norm: whitespace-only trophy sex normalizes to unknown");
    }

    // 3) MenuController::loadLastHunter() and selectHunter() handle corrupt/oversized files without throwing.
    {
        ScopedTempDir tmp("ctrl_corrupt_files");
        const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
        const SandboxProfileStore store(root);
        CareerCatalog catalog;
        ScreenFlowTrace trace;
        MenuController ctrl(store, catalog);
        ctrl.setFlowTrace(&trace);

        // Corrupt config.cfg (unterminated quote -> parseSaveScript throws).
        root.writeTextFileAtomic(root.resolveChild(pp::profile::kConfigFileName),
                                 "set last_hunter \"unterminated\r\n");
        pp::require(!ctrl.loadLastHunter(),
                    "ctrl corrupt: loadLastHunter returns false on corrupt config.cfg");
        pp::require(!ctrl.lastStatusMessage().empty(),
                    "ctrl corrupt: loadLastHunter populates lastStatusMessage on error");

        // Restore valid config.cfg pointing to a profile with corrupt DinoPrefs.txt.
        pp::profile::GameConfig goodCfg;
        goodCfg.setLastHunter("BadHunter");
        store.saveConfig(goodCfg);
        store.createProfile("BadHunter");
        root.writeTextFileAtomic(
            root.resolveNested({"profiles", "BadHunter", pp::profile::kDinoPrefsFileName}),
            "set hunter_name \"BadHunter\r\n");

        pp::require(!ctrl.loadLastHunter(),
                    "ctrl corrupt: loadLastHunter returns false on corrupt DinoPrefs.txt");
        const auto failsBeforeSelect = trace.failureCount();
        const auto selBad = ctrl.selectHunter("BadHunter");
        pp::require(!selBad.ok,
                    "ctrl corrupt: selectHunter fails cleanly on corrupt DinoPrefs.txt");
        pp::require(trace.failureCount() == failsBeforeSelect + 1u &&
                        trace.entries().back().actionId == "select_profile" &&
                        !trace.entries().back().ok,
                    "ctrl corrupt: selectHunter failure recorded in trace");

        // Valid DinoPrefs.txt but corrupt config.cfg during selectHunter.
        HunterProfileState goodState;
        goodState.name = "GoodHunter";
        pp::profile::saveProfileState(store, goodState, false);
        root.writeTextFileAtomic(root.resolveChild(pp::profile::kConfigFileName),
                                 "set last_hunter \"broken\r\n");
        const auto selCfgBad = ctrl.selectHunter("GoodHunter");
        pp::require(!selCfgBad.ok,
                    "ctrl corrupt: selectHunter fails cleanly on corrupt config.cfg");
        pp::require(trace.failureCount() == failsBeforeSelect + 2u &&
                        trace.entries().back().actionId == "select_profile" &&
                        !trace.entries().back().ok,
                    "ctrl corrupt: second selectHunter failure recorded in trace");
    }
}

void testControllerPersistenceAndCatalogBoundaries() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::DinopediaCatalog;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;
    using pp::ui::PostHuntOutcome;
    using pp::ui::ScreenFlowTrace;
    using pp::ui::ScreenId;
    using pp::ui::SettingsSnapshot;
    using pp::ui::StoreItem;

    // 1) CareerCatalog::build falls back on whitespace-only displayName for contracts and equipment.
    {
        pp::MissionScript ms;
        decltype(ms.missions)::value_type m;
        m.objectName = "Mission11";
        m.displayName = "   \t  ";
        ms.missions.push_back(m);

        pp::ProjectileScript ps;
        pp::EquipmentScript es;
        decltype(es.items)::value_type eq;
        eq.id = "TestBinocs";
        eq.ui.displayName = "  \r\n ";
        es.items.push_back(eq);

        const CareerCatalog cat = CareerCatalog::build(ms, ps, es, nullptr);
        pp::require(cat.contracts.size() == 1u && cat.contracts[0].displayName == "Mission11",
                    "catalog ws: whitespace-only contract displayName falls back to objectName");
        pp::require(cat.equipment.size() == 1u && cat.equipment[0].displayName == "TestBinocs",
                    "catalog ws: whitespace-only equipment displayName falls back to id");
    }

    // 2) MenuController persistence/view paths handle corrupt config.cfg without throwing.
    {
        ScopedTempDir tmp("ctrl_persistence_errors");
        const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
        const SandboxProfileStore store(root);

        pp::MissionScript ms;
        decltype(ms.missions)::value_type m;
        m.objectName = "Mission11";
        m.displayName = "Mission 11";
        m.mapName = "cretaceous11.zon";
        ms.missions.push_back(m);
        pp::ProjectileScript ps;
        pp::EquipmentScript es;
        decltype(es.items)::value_type eq;
        eq.id = "Scope1";
        eq.ui.displayName = "Scope 1";
        eq.ui.price = 100;
        eq.ui.baseEpisode = 1;
        eq.ui.subEpisode = 1;
        es.items.push_back(eq);
        const CareerCatalog catalog = CareerCatalog::build(ms, ps, es, nullptr);

        ScreenFlowTrace trace;
        MenuController ctrl(store, catalog);
        ctrl.setFlowTrace(&trace);

        // Corrupt config.cfg (unterminated quote).
        root.writeTextFileAtomic(root.resolveChild(pp::profile::kConfigFileName),
                                 "set last_hunter \"unterminated\r\n");

        // loadSettings returns default instead of throwing.
        const SettingsSnapshot loaded = ctrl.loadSettings();
        pp::require(loaded.lastHunter.empty(),
                    "ctrl err: loadSettings returns default snapshot on corrupt config.cfg");

        // saveSettings records failure instead of throwing.
        SettingsSnapshot toSave;
        toSave.lastHunter = "TestHunter";
        ctrl.saveSettings(toSave);
        pp::require(trace.failureCount() == 1u && !ctrl.lastStatusMessage().empty(),
                    "ctrl err: saveSettings records failure on corrupt config.cfg");

        // buildCurrentView on ProfileSelect does not throw on corrupt config.cfg.
        pp::require(ctrl.flow().transitionTo(ScreenId::ProfileSelect).ok,
                    "ctrl err: transition to ProfileSelect");
        const auto profileVm = ctrl.buildCurrentView();
        pp::require(profileVm.screenId == ScreenId::ProfileSelect,
                    "ctrl err: ProfileSelect view builds cleanly on corrupt config.cfg");

        // createHunter with selectAndSave=true fails cleanly when config.cfg is corrupt.
        const auto createRes = ctrl.createHunter("NewHunter", true);
        pp::require(!createRes.ok,
                    "ctrl err: createHunter fails cleanly on corrupt config.cfg");

        // confirmDeleteHunter fails cleanly when config.cfg is corrupt (even if profile dir removed).
        const auto reqDel = ctrl.requestDeleteHunter("NewHunter");
        pp::require(reqDel.ok, "ctrl err: requestDeleteHunter succeeds");
        const auto confDel = ctrl.confirmDeleteHunter();
        pp::require(!confDel.ok,
                    "ctrl err: confirmDeleteHunter fails cleanly on corrupt config.cfg");

        // purchase/equip/completeHunt fail cleanly when config.cfg is corrupt.
        HunterProfileState active;
        active.name = "ActiveHunter";
        active.credits = 500;
        pp::require(ctrl.flow().selectProfile(active).ok, "ctrl err: selectProfile in memory");
        const auto buyRes = ctrl.purchaseItemAndSave(StoreItem::Kind::Equipment, "Scope1", true);
        pp::require(!buyRes.ok,
                    "ctrl err: purchaseItemAndSave fails cleanly on corrupt config.cfg");
        const auto equipRes = ctrl.equipEquipmentAndSave("Scope1", false);
        pp::require(!equipRes.ok,
                    "ctrl err: equipEquipmentAndSave fails cleanly on corrupt config.cfg");

        // Corrupt DinoPrefs inside ActiveHunter profile so saveProfileState/finishHuntAndSave fail cleanly.
        pp::profile::GameConfig goodCfg;
        goodCfg.setLastHunter("ActiveHunter");
        store.saveConfig(goodCfg);
        store.createProfile("ActiveHunter");
        root.writeTextFileAtomic(
            root.resolveNested({"profiles", "ActiveHunter", pp::profile::kDinoPrefsFileName}),
            "set hunter_name \"broken\r\n");

        // Put a valid briefing/outcome path to reach InHunt.
        pp::require(ctrl.flow().transitionTo(ScreenId::ContractSelect).ok, "ctrl err: ContractSelect");
        // Write a corrupt config again for buildLaunchDescriptor safety check.
        root.writeTextFileAtomic(root.resolveChild(pp::profile::kConfigFileName),
                                 "set last_hunter \"unterminated\r\n");
        const auto desc = ctrl.buildLaunchDescriptor();
        pp::require(!desc.has_value(),
                    "ctrl err: buildLaunchDescriptor does not throw on corrupt config.cfg");

        // Verify completeHuntAndSave fails cleanly instead of throwing when not in InHunt.
        PostHuntOutcome outcome;
        outcome.succeeded = true;
        outcome.missionObjectName = "Mission11";
        const auto finishRes = ctrl.completeHuntAndSave(outcome, true);
        pp::require(!finishRes.ok,
                    "ctrl err: completeHuntAndSave fails cleanly");

        // Now actually enter ScreenId::InHunt with a corrupt DinoPrefs.txt and verify
        // completeHuntAndSave catches the save failure without throwing, rolls back flow_,
        // and records a failed trace entry.
        const std::size_t failCountBeforeInHunt = trace.failureCount();
        pp::require(ctrl.selectContract("Mission11").ok &&
                        ctrl.dispatchAction("briefing").ok &&
                        ctrl.dispatchAction("launch").ok &&
                        ctrl.flow().transitionTo(ScreenId::InHunt).ok,
                    "ctrl err: transition to InHunt");
        const auto prevCredits = ctrl.flow().activeProfile()->credits;
        const auto prevTrophyCount = ctrl.flow().activeProfile()->trophies.size();
        const auto prevCompleted = ctrl.flow().activeProfile()->completedMissions;
        const auto prevEp = ctrl.flow().activeProfile()->unlockedEpisode;
        outcome.prizeMoney = 250;
        outcome.trophy = pp::ui::TrophyRecord{"TRex", "male", 5000, "cretaceous11.zon", "Mission11"};
        const auto inHuntFinishRes = ctrl.completeHuntAndSave(outcome, true);
        pp::require(!inHuntFinishRes.ok,
                    "ctrl err: completeHuntAndSave fails cleanly in InHunt on corrupt DinoPrefs.txt");
        pp::require(ctrl.currentScreen() == ScreenId::InHunt &&
                        ctrl.flow().activeProfile()->credits == prevCredits &&
                        ctrl.flow().activeProfile()->trophies.size() == prevTrophyCount &&
                        ctrl.flow().activeProfile()->completedMissions == prevCompleted &&
                        ctrl.flow().activeProfile()->unlockedEpisode == prevEp,
                    "ctrl err: failed completeHuntAndSave rolls back CareerFlow state");
        pp::require(trace.failureCount() == failCountBeforeInHunt + 1u &&
                        !trace.entries().empty() &&
                        trace.entries().back().actionId == "complete_hunt" &&
                        !trace.entries().back().ok,
                    "ctrl err: failed completeHuntAndSave in InHunt records failed trace entry");

        // Direct finishHuntAndSave rollback check when DinoPrefs.txt is corrupt.
        pp::ui::CareerFlow adapterFlow = ctrl.flow();
        bool adapterThrew = false;
        try {
            (void)pp::profile::finishHuntAndSave(store, adapterFlow, outcome);
        } catch (const std::exception&) {
            adapterThrew = true;
        }
        pp::require(adapterThrew &&
                        adapterFlow.currentScreen() == ScreenId::InHunt &&
                        adapterFlow.activeProfile()->credits == prevCredits &&
                        adapterFlow.activeProfile()->trophies.size() == prevTrophyCount &&
                        adapterFlow.activeProfile()->completedMissions == prevCompleted,
                    "adapter err: finishHuntAndSave rolls back CareerFlow on throw");
    }

    // 2b) Verify purchaseItemAndSave / equipWeaponAndSave / equipEquipmentAndSave rollback
    // on corrupt DinoPrefs.txt.
    {
        ScopedTempDir rbTmp("ctrl_store_rollback");
        const auto rbRoot = pp::profile::SandboxRoot::fromPath(rbTmp.dir);
        pp::profile::SandboxProfileStore rbStore(rbRoot);

        pp::ProjectileScript ps;
        decltype(ps.projectiles)::value_type w;
        w.id = "RifleA";
        w.ui.hasUiMetadata = true;
        w.ui.displayName = "Rifle A";
        w.ui.price = 100;
        w.ui.baseEpisode = 1;
        w.ui.subEpisode = 1;
        ps.projectiles.push_back(w);
        pp::EquipmentScript es;
        decltype(es.items)::value_type eq;
        eq.id = "ScopeA";
        eq.ui.displayName = "Scope A";
        eq.ui.price = 50;
        eq.ui.baseEpisode = 1;
        eq.ui.subEpisode = 1;
        es.items.push_back(eq);
        const CareerCatalog rbCat = CareerCatalog::build(pp::MissionScript{}, ps, es, nullptr);

        MenuController rbCtrl(rbStore, rbCat, nullptr, true);
        pp::require(rbCtrl.createHunter("RbHunter", true).ok, "ctrl rb: createHunter");
        rbCtrl.flow().activeProfile()->ownedWeapons.insert("StarterWep");
        rbCtrl.flow().activeProfile()->ownedEquipment.insert("StarterEq");
        const auto startCredits = rbCtrl.flow().activeProfile()->credits;

        rbRoot.writeTextFileAtomic(
            rbRoot.resolveNested({"profiles", "RbHunter", pp::profile::kDinoPrefsFileName}),
            "set hunter_name \"broken\r\n");

        pp::require(!rbCtrl.purchaseItemAndSave(StoreItem::Kind::Weapon, "RifleA", true).ok &&
                        rbCtrl.flow().activeProfile()->credits == startCredits &&
                        rbCtrl.flow().activeProfile()->ownedWeapons.count("RifleA") == 0u &&
                        rbCtrl.flow().activeProfile()->equippedWeaponId.empty(),
                    "ctrl rb: purchaseItemAndSave rolls back credits/owned/equipped on save throw");
        pp::require(!rbCtrl.equipWeaponAndSave("StarterWep").ok &&
                        rbCtrl.flow().activeProfile()->equippedWeaponId.empty(),
                    "ctrl rb: equipWeaponAndSave rolls back on save throw");
        pp::require(!rbCtrl.equipEquipmentAndSave("StarterEq", true).ok &&
                        rbCtrl.flow().activeProfile()->equippedEquipmentIds.count("StarterEq") == 0u,
                    "ctrl rb: equipEquipmentAndSave rolls back on save throw");
    }

    // 2c) Verify saveProfileState pre-validates config.cfg before writing DinoPrefs.txt,
    // trophies.txt, or ep*.dat (prevents partial cross-file writes on corrupt config.cfg).
    {
        ScopedTempDir pvTmp("profile_prevalidate_cfg");
        const auto pvRoot = pp::profile::SandboxRoot::fromPath(pvTmp.dir);
        pp::profile::SandboxProfileStore pvStore(pvRoot);

        pp::MissionScript ms;
        decltype(ms.missions)::value_type m;
        m.objectName = "Mission11";
        m.displayName = "Mission 11";
        m.mapName = "cretaceous11.zon";
        ms.missions.push_back(m);
        const CareerCatalog cat = CareerCatalog::build(ms, pp::ProjectileScript{}, pp::EquipmentScript{}, nullptr);

        pp::ui::MenuController pvCtrl(pvStore, cat, nullptr, true);
        pp::require(pvCtrl.flow().transitionTo(ScreenId::ProfileSelect).ok, "preval: enter ProfileSelect");
        pp::require(pvCtrl.createHunter("PrevalHunter", true).ok, "preval: create hunter");

        const auto prefsPath = pvRoot.resolveNested({"profiles", "PrevalHunter", pp::profile::kDinoPrefsFileName});
        const auto trophiesPath = pvRoot.resolveNested({"profiles", "PrevalHunter", pp::profile::kTrophiesFileName});
        const auto ep12Path = pvRoot.resolveNested({"profiles", "PrevalHunter", "ep12.dat"});
        const std::string prefsBefore = pvRoot.readTextFile(prefsPath);

        // Corrupt config.cfg with an oversized payload (> 1 MiB).
        {
            std::ofstream out(pvRoot.resolveChild(pp::profile::kConfigFileName), std::ios::binary);
            out << std::string(pp::kMaxSaveInputBytes + 1u, 'x');
        }

        pp::require(pvCtrl.flow().transitionTo(ScreenId::ContractSelect).ok &&
                        pvCtrl.selectContract("Mission11").ok &&
                        pvCtrl.flow().enterHuntBriefing().ok &&
                        pvCtrl.flow().transitionTo(ScreenId::Loading).ok &&
                        pvCtrl.flow().transitionTo(ScreenId::InHunt).ok,
                    "preval: enter InHunt");
        const auto prevCredits = pvCtrl.flow().activeProfile()->credits;
        const auto prevEp = pvCtrl.flow().activeProfile()->unlockedEpisode;

        PostHuntOutcome pvOutcome;
        pvOutcome.succeeded = true;
        pvOutcome.missionObjectName = "Mission11";
        pvOutcome.prizeMoney = 500;
        pvOutcome.trophy = pp::ui::TrophyRecord{"TRex", "male", 4500, "cretaceous11.zon", "Mission11"};
        const auto pvRes = pvCtrl.completeHuntAndSave(pvOutcome, true);
        pp::require(!pvRes.ok, "preval: completeHuntAndSave fails on oversized config.cfg");
        pp::require(pvCtrl.currentScreen() == ScreenId::InHunt &&
                        pvCtrl.flow().activeProfile()->credits == prevCredits &&
                        pvCtrl.flow().activeProfile()->trophies.empty() &&
                        pvCtrl.flow().activeProfile()->unlockedEpisode == prevEp,
                    "preval: completeHuntAndSave rolls back CareerFlow on corrupt config.cfg");
        pp::require(pvRoot.readTextFile(prefsPath) == prefsBefore,
                    "preval: DinoPrefs.txt untouched when config.cfg fails pre-validation");
        pp::require(!std::filesystem::exists(trophiesPath),
                    "preval: trophies.txt not created when config.cfg fails pre-validation");
        pp::require(!std::filesystem::exists(ep12Path),
                    "preval: ep12.dat not created when config.cfg fails pre-validation");
    }

    // 2d) Verify prepareEpisodeProgress and saveProfileStateAndEpisodeProgress pre-validate
    // ep*.dat token and directory target before writing DinoPrefs.txt or trophies.txt.
    {
        ScopedTempDir epTmp("profile_prevalidate_ep");
        const auto epRoot = pp::profile::SandboxRoot::fromPath(epTmp.dir);
        pp::profile::SandboxProfileStore epStore(epRoot);

        pp::MissionScript ms;
        decltype(ms.missions)::value_type m;
        m.objectName = "Mission11";
        m.displayName = "Mission 11";
        m.mapName = "cretaceous11.zon";
        ms.missions.push_back(m);
        const CareerCatalog cat = CareerCatalog::build(ms, pp::ProjectileScript{}, pp::EquipmentScript{}, nullptr);

        pp::ui::MenuController epCtrl(epStore, cat, nullptr, true);
        pp::require(epCtrl.flow().transitionTo(ScreenId::ProfileSelect).ok, "ep_preval: enter ProfileSelect");
        pp::require(epCtrl.createHunter("EpHunter", true).ok, "ep_preval: create hunter");

        const auto prefsPath = epRoot.resolveNested({"profiles", "EpHunter", pp::profile::kDinoPrefsFileName});
        const auto trophiesPath = epRoot.resolveNested({"profiles", "EpHunter", pp::profile::kTrophiesFileName});
        const auto ep12Path = epRoot.resolveNested({"profiles", "EpHunter", "ep12.dat"});
        const std::string prefsBefore = epRoot.readTextFile(prefsPath);

        // prepareEpisodeProgress helper rejects malformed tokens and formats valid tokens.
        HunterProfileState hp;
        hp.name = "EpHunter";
        hp.unlockedEpisode = pp::ui::EpisodeRank{1, 2};
        const auto prepared = pp::profile::prepareEpisodeProgress(hp, "vwxyz");
        pp::require(prepared.basename == "ep12.dat" && prepared.text == "vwxyz\r\n",
                    "ep_preval: prepareEpisodeProgress formats valid token");
        bool badTokenThrew = false;
        try {
            (void)pp::profile::prepareEpisodeProgress(hp, "12345");
        } catch (const std::exception&) {
            badTokenThrew = true;
        }
        pp::require(badTokenThrew, "ep_preval: prepareEpisodeProgress rejects non-letter token");

        pp::require(epCtrl.flow().transitionTo(ScreenId::ContractSelect).ok &&
                        epCtrl.selectContract("Mission11").ok &&
                        epCtrl.flow().enterHuntBriefing().ok &&
                        epCtrl.flow().transitionTo(ScreenId::Loading).ok &&
                        epCtrl.flow().transitionTo(ScreenId::InHunt).ok,
                    "ep_preval: enter InHunt");
        const auto prevCredits = epCtrl.flow().activeProfile()->credits;
        const auto prevEp = epCtrl.flow().activeProfile()->unlockedEpisode;

        PostHuntOutcome epOutcome;
        epOutcome.succeeded = true;
        epOutcome.missionObjectName = "Mission11";
        epOutcome.prizeMoney = 500;
        epOutcome.trophy = pp::ui::TrophyRecord{"TRex", "male", 4500, "cretaceous11.zon", "Mission11"};

        // Invalid custom episode token fails before any file is written.
        const auto badRes = epCtrl.completeHuntAndSave(epOutcome, true, "BAD!");
        pp::require(!badRes.ok, "ep_preval: completeHuntAndSave fails on invalid episode token");
        pp::require(epCtrl.currentScreen() == ScreenId::InHunt &&
                        epCtrl.flow().activeProfile()->credits == prevCredits &&
                        epCtrl.flow().activeProfile()->trophies.empty() &&
                        epCtrl.flow().activeProfile()->unlockedEpisode == prevEp,
                    "ep_preval: completeHuntAndSave rolls back on invalid episode token");
        pp::require(epRoot.readTextFile(prefsPath) == prefsBefore,
                    "ep_preval: DinoPrefs.txt untouched on invalid episode token");
        pp::require(!std::filesystem::exists(trophiesPath),
                    "ep_preval: trophies.txt not created on invalid episode token");
        pp::require(!std::filesystem::exists(ep12Path),
                    "ep_preval: ep12.dat not created on invalid episode token");

        // Directory squatting at ep12.dat also fails pre-validation before any file is written.
        epRoot.ensureDirectoryExists(ep12Path);
        const auto dirRes = epCtrl.completeHuntAndSave(epOutcome, true, "ABCDE");
        pp::require(!dirRes.ok, "ep_preval: completeHuntAndSave fails when ep12.dat is a directory");
        pp::require(epCtrl.currentScreen() == ScreenId::InHunt &&
                        epCtrl.flow().activeProfile()->credits == prevCredits &&
                        epCtrl.flow().activeProfile()->trophies.empty() &&
                        epCtrl.flow().activeProfile()->unlockedEpisode == prevEp,
                    "ep_preval: completeHuntAndSave rolls back when ep12.dat is a directory");
        pp::require(epRoot.readTextFile(prefsPath) == prefsBefore,
                    "ep_preval: DinoPrefs.txt untouched when ep12.dat is a directory");
        pp::require(!std::filesystem::exists(trophiesPath),
                    "ep_preval: trophies.txt not created when ep12.dat is a directory");
    }

    // 2e) createHunter / selectHunter / confirmDeleteHunter pre-validate config.cfg:
    // no orphan profile directory on failed create, and no partial delete or cleared
    // active profile when config.cfg is a directory or exceeds the 1 MiB limit.
    {
        ScopedTempDir cfgDirTmp("menu_cfg_preval_dir");
        const auto cfgDirRoot = pp::profile::SandboxRoot::fromPath(cfgDirTmp.dir);
        pp::profile::SandboxProfileStore cfgDirStore(cfgDirRoot);
        const CareerCatalog emptyCat =
            CareerCatalog::build(pp::MissionScript{}, pp::ProjectileScript{}, pp::EquipmentScript{}, nullptr);

        // Seed an existing hunter while config.cfg is still valid.
        MenuController ctrl(cfgDirStore, emptyCat, nullptr, true);
        pp::require(ctrl.createHunter("ExistingHunter", true).ok,
                    "cfg_preval: seed ExistingHunter");
        pp::require(ctrl.flow().activeProfile().has_value() &&
                        ctrl.flow().activeProfile()->name == "ExistingHunter",
                    "cfg_preval: ExistingHunter is active");

        // Replace config.cfg with a directory.
        const auto cfgPath = cfgDirRoot.resolveChild(pp::profile::kConfigFileName);
        pp::require(cfgDirRoot.removeFileIfExists(cfgPath), "cfg_preval: remove config.cfg");
        std::filesystem::create_directory(cfgPath);

        // createHunter with selectAndSave=true must fail without leaving an orphan directory.
        pp::require(!ctrl.createHunter("OrphanCheck", true).ok,
                    "cfg_preval: createHunter fails when config.cfg is a directory");
        pp::require(!std::filesystem::exists(cfgDirRoot.resolveNested({"profiles", "OrphanCheck"})),
                    "cfg_preval: no orphan profile directory created when config.cfg is a directory");

        // selectHunter must fail without replacing activeProfile.
        pp::require(!ctrl.selectHunter("ExistingHunter").ok,
                    "cfg_preval: selectHunter fails when config.cfg is a directory");
        pp::require(ctrl.flow().activeProfile().has_value() &&
                        ctrl.flow().activeProfile()->name == "ExistingHunter",
                    "cfg_preval: activeProfile intact after failed selectHunter");

        // confirmDeleteHunter must fail BEFORE deleting ExistingHunter or clearing activeProfile.
        pp::require(ctrl.requestDeleteHunter("ExistingHunter").ok,
                    "cfg_preval: requestDeleteHunter ExistingHunter");
        pp::require(!ctrl.confirmDeleteHunter().ok,
                    "cfg_preval: confirmDeleteHunter fails when config.cfg is a directory");
        pp::require(std::filesystem::is_directory(
                        cfgDirRoot.resolveNested({"profiles", "ExistingHunter"})),
                    "cfg_preval: ExistingHunter directory preserved when config.cfg is a directory");
        pp::require(ctrl.flow().activeProfile().has_value() &&
                        ctrl.flow().activeProfile()->name == "ExistingHunter",
                    "cfg_preval: activeProfile preserved when config.cfg is a directory");

        // Remove directory and replace config.cfg with an oversized file (> 1 MiB).
        std::filesystem::remove(cfgPath);
        {
            std::ofstream bigOut(cfgPath, std::ios::binary | std::ios::trunc);
            bigOut << std::string(pp::kMaxSaveInputBytes + 1u, 'A');
        }
        pp::require(ctrl.requestDeleteHunter("ExistingHunter").ok,
                    "cfg_preval: requestDeleteHunter ExistingHunter (oversized cfg)");
        pp::require(!ctrl.confirmDeleteHunter().ok,
                    "cfg_preval: confirmDeleteHunter fails when config.cfg exceeds 1 MiB");
        pp::require(std::filesystem::is_directory(
                        cfgDirRoot.resolveNested({"profiles", "ExistingHunter"})),
                    "cfg_preval: ExistingHunter directory preserved when config.cfg exceeds 1 MiB");
        pp::require(ctrl.flow().activeProfile().has_value() &&
                        ctrl.flow().activeProfile()->name == "ExistingHunter",
                    "cfg_preval: activeProfile preserved when config.cfg exceeds 1 MiB");
    }

    // 2f) MenuController::lastStatusMessage() stays in sync with failures (no stale success text)
    // and saveSettings() records a failed trace entry when config.cfg is a directory.
    {
        ScopedTempDir statusTmp("menu_status_sync");
        const auto statusRoot = pp::profile::SandboxRoot::fromPath(statusTmp.dir);
        pp::profile::SandboxProfileStore statusStore(statusRoot);
        const CareerCatalog emptyCat =
            CareerCatalog::build(pp::MissionScript{}, pp::ProjectileScript{}, pp::EquipmentScript{}, nullptr);

        ScreenFlowTrace trace;
        MenuController ctrl(statusStore, emptyCat, nullptr, true);
        ctrl.setFlowTrace(&trace);

        pp::require(ctrl.createHunter("StatusHunter", true).ok &&
                        ctrl.lastStatusMessage() == "Created hunter StatusHunter",
                    "status_sync: initial createHunter sets success status");

        const auto badCreate = ctrl.createHunter("   ", true);
        pp::require(!badCreate.ok && ctrl.lastStatusMessage() == badCreate.error,
                    "status_sync: createHunter failure updates lastStatusMessage");

        const auto badSelect = ctrl.selectHunter("NoSuchHunter");
        pp::require(!badSelect.ok && ctrl.lastStatusMessage() == badSelect.error,
                    "status_sync: selectHunter failure updates lastStatusMessage");

        const auto badConfirm = ctrl.confirmDeleteHunter();
        pp::require(!badConfirm.ok && ctrl.lastStatusMessage() == badConfirm.error,
                    "status_sync: confirmDeleteHunter failure updates lastStatusMessage");

        const auto badContract = ctrl.selectContract("NoSuchMission");
        pp::require(!badContract.ok && ctrl.lastStatusMessage() == badContract.error,
                    "status_sync: selectContract failure updates lastStatusMessage");

        const auto badPurchase = ctrl.purchaseItemAndSave(StoreItem::Kind::Weapon, "NoSuchWeapon", false);
        pp::require(!badPurchase.ok && ctrl.lastStatusMessage() == badPurchase.error,
                    "status_sync: purchaseItemAndSave failure updates lastStatusMessage");

        const auto badAction = ctrl.dispatchAction("nonexistent_action");
        pp::require(!badAction.ok && ctrl.lastStatusMessage() == badAction.error,
                    "status_sync: dispatchAction failure updates lastStatusMessage");

        // Replace config.cfg with a directory and verify saveSettings records failure.
        const auto cfgPath = statusRoot.resolveChild(pp::profile::kConfigFileName);
        pp::require(statusRoot.removeFileIfExists(cfgPath), "status_sync: remove config.cfg");
        std::filesystem::create_directory(cfgPath);
        const std::size_t failsBeforeSaveSettings = trace.failureCount();
        SettingsSnapshot snap;
        snap.lastHunter = "StatusHunter";
        ctrl.saveSettings(snap);
        pp::require(trace.failureCount() == failsBeforeSaveSettings + 1u &&
                        !ctrl.lastStatusMessage().empty() &&
                        trace.entries().back().actionId == "save_settings" &&
                        !trace.entries().back().ok &&
                        ctrl.lastStatusMessage() == trace.entries().back().message,
                    "status_sync: saveSettings failure updates lastStatusMessage and trace");
    }

    // 3) Trophy/screen model audit checks: ASCII-only toLowerKey and PostHuntSummary row.id fallback.
    {
        pp::require(pp::ui::toLowerKey("T-ReX\xC0") == std::string("t-rex\xC0"),
                    "trophy audit: toLowerKey preserves non-ASCII bytes");

        pp::MissionScript ms;
        decltype(ms.missions)::value_type m;
        m.objectName = "Mission11";
        m.displayName = "Mission 11";
        m.mapName = "cretaceous11.zon";
        ms.missions.push_back(m);
        const CareerCatalog cat = CareerCatalog::build(ms, pp::ProjectileScript{}, pp::EquipmentScript{}, nullptr);

        pp::ui::CareerFlow summaryFlow;
        HunterProfileState hp;
        hp.name = "AuditHunter";
        pp::require(summaryFlow.selectProfile(hp).ok &&
                        summaryFlow.transitionTo(ScreenId::ContractSelect).ok &&
                        summaryFlow.selectContract(cat, "Mission11", false).ok &&
                        summaryFlow.enterHuntBriefing().ok &&
                        summaryFlow.transitionTo(ScreenId::Loading).ok &&
                        summaryFlow.transitionTo(ScreenId::InHunt).ok,
                    "screen audit: enter InHunt for PostHuntSummary check");
        PostHuntOutcome blankTrophyOutcome;
        blankTrophyOutcome.succeeded = true;
        blankTrophyOutcome.missionObjectName = "Mission11";
        blankTrophyOutcome.trophy = pp::ui::TrophyRecord{"   ", " ", 100, "map", "Mission11"};
        pp::require(summaryFlow.finishHunt(blankTrophyOutcome).ok, "screen audit: finishHunt");
        const auto vm = pp::ui::buildPostHuntSummaryView(summaryFlow);
        pp::require(vm.rows.size() == 1u &&
                        vm.rows[0].id == "Unknown" &&
                        vm.rows[0].title == "Unknown" &&
                        vm.rows[0].subtitle == "unknown",
                    "screen audit: PostHuntSummary row.id falls back to Unknown on whitespace species");
    }

    // 4) DinopediaCatalog handles malformed stat/speed lines cleanly.
    {
        const DinopediaCatalog dino = DinopediaCatalog::buildFromSss(
            "object TestDino:Herbivore\n"
            "{\n"
            "  set walkspeed 12.5\n"
            "  set runspeed 24.0\n"
            "  set weight \"bad:data\"\n"
            "}\n");
        const auto* card = dino.find("TestDino");
        pp::require(card != nullptr, "dinopedia: TestDino parsed");
        pp::require(!card->weightLbs.valid, "dinopedia: invalid weight range marked invalid");
    }
}

void testSessionBridgeAndHostFallbackEdgeCases() {
    using namespace pp::ui;

    // 1) CareerSessionBridge::buildDescriptor falls back from whitespace-only briefing fields.
    {
        pp::ui::ContractEntry contract;
        contract.objectName = "Mission21";
        contract.displayName = "   ";
        contract.mapName = "jurassic21.zon";
        contract.timeOfDay = "06:30";
        contract.rewardCredits = 1200;
        contract.winWeight = 4500;
        contract.isTrophyHunt = true;

        HuntBriefingData briefing;
        briefing.hunterName = "HostHunter";
        briefing.contractObjectName = "  \t ";
        briefing.contractDisplayName = "   ";
        briefing.mapName = " \r\n ";
        briefing.timeOfDay = "  ";
        briefing.rewardCredits = 1200;

        const HuntLaunchDescriptor withContract =
            CareerSessionBridge::buildDescriptor(briefing, &contract, nullptr);
        pp::require(withContract.isValid() &&
                        withContract.contractObjectName == "Mission21" &&
                        withContract.contractDisplayName == "Mission21" &&
                        withContract.zoneName == "jurassic21.zon" &&
                        withContract.timeOfDay == "06:30" &&
                        withContract.winWeight == 4500 &&
                        withContract.isTrophyHunt,
                    "session_bridge: whitespace-only briefing fields fall back to ContractEntry");

        HuntBriefingData bareBriefing;
        bareBriefing.hunterName = "HostHunter";
        bareBriefing.contractObjectName = "Mission22";
        bareBriefing.contractDisplayName = "   ";
        bareBriefing.mapName = "cretaceous22.zon";
        const HuntLaunchDescriptor withoutContract =
            CareerSessionBridge::buildDescriptor(bareBriefing, nullptr, nullptr);
        pp::require(withoutContract.isValid() &&
                        withoutContract.contractDisplayName == "Mission22",
                    "session_bridge: whitespace-only displayName falls back to contractObjectName");
    }

    // 2) MenuController host fallback paths when config.cfg is a directory (unreadable):
    //    - buildLaunchDescriptor() falls back to default SettingsSnapshot values without throwing
    //    - loadLastHunter() updates lastStatusMessage() and records a failed trace entry
    //    - buildCurrentView() on ProfileSelect omits lastHunter without throwing
    {
        ScopedTempDir tmp("m6_host_fallback");
        const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
        pp::profile::SandboxProfileStore store(root);

        pp::MissionScript ms;
        decltype(ms.missions)::value_type m;
        m.objectName = "Mission31";
        m.displayName = "Mission 31";
        m.mapName = "cretaceous31.zon";
        ms.missions.push_back(m);
        const CareerCatalog catalog =
            CareerCatalog::build(ms, pp::ProjectileScript{}, pp::EquipmentScript{}, nullptr);

        ScreenFlowTrace trace;
        MenuController ctrl(store, catalog, nullptr, false);
        ctrl.setFlowTrace(&trace);

        pp::require(ctrl.createHunter("HostHunter", true).ok, "host_fallback: create HostHunter");
        pp::require(ctrl.flow().transitionTo(ScreenId::ContractSelect).ok &&
                        ctrl.selectContract("Mission31").ok &&
                        ctrl.flow().enterHuntBriefing().ok,
                    "host_fallback: enter HuntBriefing");

        // Replace config.cfg with a directory so store_.loadConfig() throws.
        const auto cfgPath = root.resolveChild(pp::profile::kConfigFileName);
        pp::require(root.removeFileIfExists(cfgPath), "host_fallback: remove config.cfg");
        std::filesystem::create_directory(cfgPath);

        const auto desc = ctrl.buildLaunchDescriptor();
        pp::require(desc.has_value() && desc->isValid() &&
                        desc->contractObjectName == "Mission31" &&
                        desc->fov == 90 &&
                        desc->autoReloadEnabled &&
                        desc->hudEnabled,
                    "host_fallback: buildLaunchDescriptor uses default SettingsSnapshot when config.cfg unreadable");

        const std::size_t failsBefore = trace.failureCount();
        pp::require(!ctrl.loadLastHunter(), "host_fallback: loadLastHunter returns false when config.cfg unreadable");
        pp::require(trace.failureCount() == failsBefore + 1u &&
                        trace.entries().back().actionId == "load_last_hunter" &&
                        !trace.entries().back().ok &&
                        ctrl.lastStatusMessage() == trace.entries().back().message,
                    "host_fallback: loadLastHunter records failed trace and syncs lastStatusMessage");

        pp::require(ctrl.flow().transitionTo(ScreenId::ContractSelect).ok &&
                        ctrl.flow().transitionTo(ScreenId::MainMenu).ok &&
                        ctrl.flow().transitionTo(ScreenId::ProfileSelect).ok,
                    "host_fallback: navigate to ProfileSelect");
        const auto vm = ctrl.buildCurrentView();
        pp::require(vm.screenId == ScreenId::ProfileSelect && vm.rows.size() == 1u &&
                        vm.rows[0].id == "HostHunter" && vm.rows[0].badge == "Active",
                    "host_fallback: ProfileSelect buildCurrentView stays resilient when config.cfg unreadable");
    }

    // 3) MenuController::loadLastHunter() succeeds and records a trace entry when config.cfg is valid.
    {
        ScopedTempDir tmp("m6_load_last_hunter_ok");
        const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
        pp::profile::SandboxProfileStore store(root);

        pp::ui::HunterProfileState saved;
        saved.name = "ResumeHunter";
        saved.credits = 750;
        pp::profile::saveProfileState(store, saved, true);

        const CareerCatalog catalog =
            CareerCatalog::build(pp::MissionScript{}, pp::ProjectileScript{}, pp::EquipmentScript{}, nullptr);
        ScreenFlowTrace trace;
        MenuController ctrl(store, catalog, nullptr, true);
        ctrl.setFlowTrace(&trace);

        pp::require(ctrl.loadLastHunter() &&
                        ctrl.flow().activeProfile().has_value() &&
                        ctrl.flow().activeProfile()->name == "ResumeHunter" &&
                        ctrl.flow().activeProfile()->credits == 750 &&
                        ctrl.lastStatusMessage() == "Loaded hunter ResumeHunter" &&
                        !trace.entries().empty() &&
                        trace.entries().back().actionId == "load_last_hunter" &&
                        trace.entries().back().ok &&
                        trace.entries().back().payload == "ResumeHunter",
                    "host_fallback: loadLastHunter records OK trace and updates lastStatusMessage");
    }
}

void testLoadingCreditsInHuntAndSettingsViewModels() {
    using namespace pp::ui;

    // 1) Pure view-model check for Loading without briefing/profile.
    {
        CareerFlow emptyFlow;
        const auto loadVm = buildLoadingView(emptyFlow);
        pp::require(loadVm.screenId == ScreenId::Loading &&
                        loadVm.screenKey == "loading_screen" &&
                        loadVm.title == kLoadingProgressText &&
                        !loadVm.summaryLines.empty() &&
                        loadVm.summaryLines[0] == "No hunt briefing prepared.",
                    "loading_vm: empty flow summary");
        const auto* enterAct = loadVm.findAction("enter_hunt");
        const auto* cancelAct = loadVm.findAction("cancel");
        pp::require(enterAct && !enterAct->enabled && !enterAct->disabledReason.empty() &&
                        cancelAct && !cancelAct->enabled && !cancelAct->disabledReason.empty(),
                    "loading_vm: actions disabled without briefing/profile");

        const auto huntVm = buildInHuntView(emptyFlow);
        pp::require(huntVm.screenId == ScreenId::InHunt &&
                        huntVm.screenKey == "in_hunt" &&
                        huntVm.findAction("main_menu") != nullptr &&
                        huntVm.findAction("main_menu")->enabled,
                    "inhunt_vm: empty flow allows abort to MainMenu");
    }

    // 2) MenuController wiring for Credits, Loading (cancel + enter_hunt), InHunt,
    //    and buildSettingsViewModel() (saved values + corrupt config.cfg fallback).
    {
        ScopedTempDir tmp("m6_screen_views_credits_loading");
        const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
        pp::profile::SandboxProfileStore store(root);

        CareerCatalog catalog;
        ContractEntry c;
        c.objectName = "Mission11";
        c.displayName = "   "; // whitespace-only -> falls back to Mission11
        c.mapName = "cretaceous13.zon";
        c.timeOfDay = "   "; // whitespace-only -> omitted
        c.rewardCredits = 400;
        catalog.contracts.push_back(c);

        ScreenFlowTrace trace;
        MenuController ctrl(store, catalog, nullptr, true);
        ctrl.setFlowTrace(&trace);

        // Credits flow
        pp::require(ctrl.dispatchAction("credits").ok &&
                        ctrl.currentScreen() == ScreenId::Credits,
                    "credits_vm: enter Credits");
        const auto creditsVm = ctrl.buildCurrentView();
        pp::require(creditsVm.screenId == ScreenId::Credits &&
                        creditsVm.screenKey == "credit_screen" &&
                        creditsVm.title == "Credits" &&
                        creditsVm.findAction("back") != nullptr &&
                        creditsVm.findAction("back")->enabled,
                    "credits_vm: back action enabled");
        pp::require(ctrl.dispatchAction("back").ok &&
                        ctrl.currentScreen() == ScreenId::MainMenu,
                    "credits_vm: back returns to MainMenu");

        // Loading cancel flow
        pp::require(ctrl.createHunter("ViewHunter", true).ok &&
                        ctrl.dispatchAction("contracts").ok &&
                        ctrl.selectContract("Mission11").ok &&
                        ctrl.dispatchAction("briefing").ok &&
                        ctrl.dispatchAction("launch").ok &&
                        ctrl.currentScreen() == ScreenId::Loading,
                    "loading_vm: navigate to Loading");
        const auto loadingVm = ctrl.buildCurrentView();
        const bool hasMissionFallback =
            std::find(loadingVm.summaryLines.begin(), loadingVm.summaryLines.end(),
                      "Mission: Mission11") != loadingVm.summaryLines.end();
        const bool hasZone =
            std::find(loadingVm.summaryLines.begin(), loadingVm.summaryLines.end(),
                      "Zone: cretaceous13.zon") != loadingVm.summaryLines.end();
        bool hasTimeLine = false;
        for (const auto& line : loadingVm.summaryLines) {
            if (line.rfind("Time: ", 0) == 0) hasTimeLine = true;
        }
        pp::require(loadingVm.screenId == ScreenId::Loading &&
                        hasMissionFallback && hasZone && !hasTimeLine &&
                        loadingVm.findAction("enter_hunt") != nullptr &&
                        loadingVm.findAction("enter_hunt")->enabled &&
                        loadingVm.findAction("cancel") != nullptr &&
                        loadingVm.findAction("cancel")->enabled,
                    "loading_vm: briefing summary fallbacks and enabled actions");
        pp::require(ctrl.dispatchAction("cancel").ok &&
                        ctrl.currentScreen() == ScreenId::ContractSelect,
                    "loading_vm: cancel returns to ContractSelect");

        // Loading -> InHunt -> Abort to MainMenu
        pp::require(ctrl.dispatchAction("briefing").ok &&
                        ctrl.dispatchAction("launch").ok &&
                        ctrl.dispatchAction("enter_hunt").ok &&
                        ctrl.currentScreen() == ScreenId::InHunt,
                    "inhunt_vm: enter_hunt transitions to InHunt");
        const auto inHuntVm = ctrl.buildCurrentView();
        const bool inHuntHasMission =
            std::find(inHuntVm.summaryLines.begin(), inHuntVm.summaryLines.end(),
                      "Mission: Mission11") != inHuntVm.summaryLines.end();
        pp::require(inHuntVm.screenId == ScreenId::InHunt &&
                        inHuntHasMission &&
                        inHuntVm.findAction("main_menu") != nullptr &&
                        inHuntVm.findAction("main_menu")->enabled,
                    "inhunt_vm: active briefing summary and abort action");
        pp::require(ctrl.dispatchAction("main_menu").ok &&
                        ctrl.currentScreen() == ScreenId::MainMenu,
                    "inhunt_vm: abort returns to MainMenu");

        // Settings view-model helper reflects saved settings and falls back on unreadable config.cfg.
        SettingsSnapshot s;
        s.lastHunter = "ViewHunter";
        s.fov = 75;
        s.hudEnabled = false;
        ctrl.saveSettings(s);
        const auto settingsVm = ctrl.buildSettingsViewModel();
        pp::require(settingsVm.screenKey == "settings" &&
                        settingsVm.title == "Settings" &&
                        settingsVm.findRow("cl_fov") != nullptr &&
                        settingsVm.findRow("cl_fov")->value == "75" &&
                        settingsVm.findRow("cl_hud") != nullptr &&
                        settingsVm.findRow("cl_hud")->value == "Off",
                    "settings_vm: reflects saved config.cfg values");

        const auto cfgPath = root.resolveChild(pp::profile::kConfigFileName);
        pp::require(root.removeFileIfExists(cfgPath), "settings_vm: remove config.cfg");
        std::filesystem::create_directory(cfgPath);
        const auto fallbackSettingsVm = ctrl.buildSettingsViewModel();
        pp::require(fallbackSettingsVm.screenKey == "settings" &&
                        fallbackSettingsVm.findRow("cl_fov") != nullptr &&
                        fallbackSettingsVm.findRow("cl_fov")->value == "90" &&
                        fallbackSettingsVm.findRow("cl_hud") != nullptr &&
                        fallbackSettingsVm.findRow("cl_hud")->value == "On",
                    "settings_vm: falls back to default SettingsSnapshot when config.cfg unreadable");
    }
}

void testLastMissionAndPreviewAssetKeys() {
    using namespace pp::ui;

    // 1) GameConfig::last_mission round-trip and whitespace-only normalization.
    {
        ScopedTempDir tmp("last_mission_cfg");
        const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
        pp::profile::SandboxProfileStore store(root);

        pp::profile::GameConfig cfg;
        cfg.setLastHunter("RexHunter");
        cfg.setLastMission("Mission23");
        store.saveConfig(cfg);

        const auto loaded = store.loadConfig();
        pp::require(loaded.lastHunter() == "RexHunter" &&
                        loaded.lastMission() == "Mission23",
                    "last_mission: GameConfig round-trip");

        const SettingsSnapshot snap = pp::profile::toSettingsSnapshot(loaded);
        pp::require(snap.lastHunter == "RexHunter" &&
                        snap.lastMission == "Mission23",
                    "last_mission: toSettingsSnapshot reads last_mission");

        const auto vm = buildSettingsView(snap);
        bool sawLastMission = false;
        for (const auto& line : vm.summaryLines) {
            if (line == "Last mission: Mission23") sawLastMission = true;
        }
        pp::require(sawLastMission, "last_mission: buildSettingsView includes Last mission line");

        // Whitespace-only lastMission does not overwrite existing value in applySettingsSnapshot,
        // and GameConfig::setLastMission normalizes whitespace-only to empty string.
        SettingsSnapshot wsSnap;
        wsSnap.lastMission = "   \t ";
        pp::profile::GameConfig preserved = loaded;
        pp::profile::applySettingsSnapshot(preserved, wsSnap);
        pp::require(preserved.lastMission() == "Mission23",
                    "last_mission: applySettingsSnapshot ignores whitespace-only value");

        preserved.setLastMission("   \t ");
        pp::require(preserved.lastMission().empty(),
                    "last_mission: GameConfig::setLastMission normalizes whitespace-only to empty");

        const auto emptyVm = buildSettingsView(wsSnap);
        for (const auto& line : emptyVm.summaryLines) {
            pp::require(line.rfind("Last mission:", 0) != 0,
                        "last_mission: buildSettingsView omits whitespace-only lastMission");
        }
    }

    // 2) Authentic preview asset keys & credit badge helpers.
    {
        pp::require(formatCreditsBadge(1250) == "CREDIT: $1250",
                    "preview_keys: formatCreditsBadge matches binary format");
        pp::require(loadingBackgroundAssetKey(true) == "loading_screen:trophy_bg" &&
                        loadingBackgroundAssetKey(false).empty(),
                    "preview_keys: loadingBackgroundAssetKey");
        pp::require(dinopediaPreviewAssetKey("TRex") == "dino_pedia_previews:trex" &&
                        dinopediaPreviewAssetKey("   ").empty() &&
                        dinopediaPreviewAssetKey("").empty(),
                    "preview_keys: dinopediaPreviewAssetKey");

        ContractEntry randomContract;
        randomContract.isRandom = true;
        randomContract.requiredBaseEpisode = 2;
        randomContract.requiredSubEpisode = 1;
        pp::require(missionPreviewAssetKey(randomContract) == "mission_previews:random",
                    "preview_keys: random contract");

        ContractEntry epContract;
        epContract.requiredBaseEpisode = 3;
        epContract.requiredSubEpisode = 2;
        pp::require(missionPreviewAssetKey(epContract) == "mission_previews:e3_m2",
                    "preview_keys: episode contract");

        ContractEntry invalidContract;
        invalidContract.requiredBaseEpisode = 9;
        invalidContract.requiredSubEpisode = 1;
        pp::require(missionPreviewAssetKey(invalidContract).empty(),
                    "preview_keys: out-of-range episode returns empty");
    }
}

void testViewModelAssetKeyWiringAndLastMissionController() {
    using namespace pp::ui;

    // Star asset keys and authentic loadout limit constants.
    pp::require(missionStarAssetKey(true, true) == "choose_mission:big_star_hi",
                "star_keys: big highlighted");
    pp::require(missionStarAssetKey(true, false) == "choose_mission:big_star_lo",
                "star_keys: big dim");
    pp::require(missionStarAssetKey(false, true) == "choose_mission:small_star_hi",
                "star_keys: small highlighted");
    pp::require(missionStarAssetKey(false, false) == "choose_mission:small_star_lo",
                "star_keys: small dim");
    pp::require(kMaxLoadoutWeapons == 2u, "loadout_caps: max weapons is 2");
    pp::require(kMaxLoadoutEquipment == 3u, "loadout_caps: max equipment is 3");

    // View-model wiring without active profile leaves creditsBadge empty.
    CareerFlow emptyFlow;
    pp::require(buildMainMenuView(emptyFlow).creditsBadge.empty(),
                "vm_wiring: main menu creditsBadge empty without profile");

    CareerCatalog catalog;
    ContractEntry regular;
    regular.objectName = "E1M2";
    regular.displayName = "Valley Hunt";
    regular.mapName = "Zone1";
    regular.rewardCredits = 250;
    regular.requiredBaseEpisode = 1;
    regular.requiredSubEpisode = 2;
    catalog.contracts.push_back(regular);

    ContractEntry trophy;
    trophy.objectName = "TrophyRex";
    trophy.displayName = "Rex Trophy";
    trophy.mapName = "Zone4";
    trophy.rewardCredits = 1000;
    trophy.isTrophyHunt = true;
    trophy.requiredBaseEpisode = 1;
    trophy.requiredSubEpisode = 1;
    catalog.contracts.push_back(trophy);

    ContractEntry random;
    random.objectName = "RandomMission";
    random.displayName = "Random Hunt";
    random.isRandom = true;
    random.requiredBaseEpisode = 1;
    random.requiredSubEpisode = 1;
    catalog.contracts.push_back(random);

    HunterProfileState profile;
    profile.name = "AssetHunter";
    profile.credits = 1500;
    profile.unlockedEpisode = EpisodeRank{1, 2};
    CareerFlow flow;
    pp::require(flow.selectProfile(profile).ok, "vm_wiring: selectProfile");

    const auto mainVm = buildMainMenuView(flow);
    pp::require(mainVm.creditsBadge == "CREDIT: $1500", "vm_wiring: main menu creditsBadge");

    const auto contractVm = buildContractSelectView(flow, catalog);
    pp::require(contractVm.creditsBadge == "CREDIT: $1500", "vm_wiring: contract creditsBadge");
    pp::require(contractVm.findRow("E1M2") != nullptr &&
                    contractVm.findRow("E1M2")->previewAssetKey == "mission_previews:e1_m2",
                "vm_wiring: regular contract previewAssetKey");
    pp::require(contractVm.findRow("RandomMission") != nullptr &&
                    contractVm.findRow("RandomMission")->previewAssetKey == "mission_previews:random",
                "vm_wiring: random contract previewAssetKey");

    const auto loadoutVm = buildLoadoutStoreView(flow, catalog);
    pp::require(loadoutVm.creditsBadge == "CREDIT: $1500", "vm_wiring: loadout creditsBadge");

    // Loading view backgroundAssetKey reflects trophy vs non-trophy contract.
    pp::require(flow.selectContract(catalog, "E1M2").ok, "vm_wiring: select regular contract");
    pp::require(buildLoadingView(flow).backgroundAssetKey.empty(),
                "vm_wiring: non-trophy loading background empty");
    pp::require(flow.selectContract(catalog, "TrophyRex").ok, "vm_wiring: select trophy contract");
    pp::require(buildLoadingView(flow).backgroundAssetKey == "loading_screen:trophy_bg",
                "vm_wiring: trophy loading background populated");

    // Dinopedia previewAssetKey wired into each row.
    const std::string dinoScript =
        "object Dinosaur\n{\n"
        "  set Carnivore false\n"
        "}\n"
        "object Carnivore:Dinosaur\n{\n"
        "  set Carnivore true\n"
        "}\n"
        "object TRex:Carnivore\n{\n"
        "  set Desc \"Apex predator\"\n"
        "}\n";
    const auto dinoCatalog = DinopediaCatalog::buildFromSss(dinoScript);
    const auto dinoVm = buildDinopediaView(dinoCatalog);
    pp::require(dinoVm.findRow("TRex") != nullptr &&
                    dinoVm.findRow("TRex")->previewAssetKey == "dino_pedia_previews:trex",
                "vm_wiring: dinopedia previewAssetKey");

    // MenuController loadLastMission / saveLastMission round-trip, whitespace clear, and error path.
    ScopedTempDir tmp("last_mission_ctrl");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const pp::profile::SandboxProfileStore store(root);
    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    pp::require(ctrl.loadLastMission().empty(), "ctrl_last_mission: initially empty");
    pp::require(ctrl.saveLastMission("E1M2").ok, "ctrl_last_mission: save E1M2");
    pp::require(ctrl.loadLastMission() == "E1M2", "ctrl_last_mission: load E1M2");
    pp::require(ctrl.lastStatusMessage() == "Saved last mission E1M2",
                "ctrl_last_mission: status after save");
    pp::require(!trace.entries().empty() && trace.entries().back().actionId == "save_last_mission" &&
                    trace.entries().back().payload == "E1M2" && trace.entries().back().ok,
                "ctrl_last_mission: trace recorded save");

    pp::require(ctrl.saveLastMission("   \t").ok, "ctrl_last_mission: whitespace clears");
    pp::require(ctrl.loadLastMission().empty(), "ctrl_last_mission: cleared after whitespace");
    pp::require(ctrl.lastStatusMessage() == "Cleared last mission",
                "ctrl_last_mission: status after clear");

    // Corrupt config.cfg (directory) -> load returns empty, save fails and records trace.
    const auto cfgPath = tmp.dir / "config.cfg";
    std::filesystem::remove(cfgPath);
    std::filesystem::create_directory(cfgPath);
    pp::require(ctrl.loadLastMission().empty(), "ctrl_last_mission: dir config returns empty");
    const auto failRes = ctrl.saveLastMission("TrophyRex");
    pp::require(!failRes.ok, "ctrl_last_mission: save fails on directory config.cfg");
    pp::require(ctrl.lastStatusMessage() == failRes.error,
                "ctrl_last_mission: status matches failure error");
    pp::require(!trace.entries().back().ok &&
                    trace.entries().back().actionId == "save_last_mission",
                "ctrl_last_mission: failed save traced");
}

void testTrophyRoomZoneAndMissionSummary() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;
    using pp::ui::TrophyRecord;

    ScopedTempDir tmp("tr_zone_mission_summary");
    const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // No active profile -> nullopt.
    pp::require(!ctrl.buildActiveTrophyZoneSummaryViewModel().has_value(),
                "trzm: inactive zone summary returns nullopt");
    pp::require(!ctrl.buildActiveTrophyMissionSummaryViewModel().has_value(),
                "trzm: inactive mission summary returns nullopt");

    // Blank/whitespace/missing guards.
    pp::require(!ctrl.buildHunterTrophyZoneSummaryViewModel("").has_value(),
                "trzm: empty hunter zone summary returns nullopt");
    pp::require(!ctrl.buildHunterTrophyZoneSummaryViewModel("   ").has_value(),
                "trzm: whitespace hunter zone summary returns nullopt");
    pp::require(!ctrl.buildHunterTrophyZoneSummaryViewModel("Ghost").has_value(),
                "trzm: missing hunter zone summary returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyZoneSummaryViewModel("").has_value(),
                "trzm: empty backup zone summary returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyZoneSummaryViewModel("MissingSnap").has_value(),
                "trzm: missing backup zone summary returns nullopt");
    pp::require(!ctrl.buildHunterTrophyMissionSummaryViewModel("").has_value(),
                "trzm: empty hunter mission summary returns nullopt");
    pp::require(!ctrl.buildHunterTrophyMissionSummaryViewModel("   ").has_value(),
                "trzm: whitespace hunter mission summary returns nullopt");
    pp::require(!ctrl.buildHunterTrophyMissionSummaryViewModel("Ghost").has_value(),
                "trzm: missing hunter mission summary returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyMissionSummaryViewModel("MissingSnap").has_value(),
                "trzm: missing backup mission summary returns nullopt");

    // Empty active profile summaries.
    pp::require(ctrl.createHunter("EmptyZM").ok, "trzm: create EmptyZM");
    const auto emptyZone = ctrl.buildActiveTrophyZoneSummaryViewModel();
    pp::require(emptyZone.has_value() &&
                    emptyZone->screenKey == "active_trophy_zone_summary" &&
                    emptyZone->rows.empty() &&
                    emptyZone->summaryLines.size() == 4u &&
                    emptyZone->summaryLines[1] == "Zones: 0" &&
                    emptyZone->summaryLines[2] == "Total trophies: 0" &&
                    emptyZone->summaryLines[3] == "No trophies recorded.",
                "trzm: empty active zone summary has expected empty text");
    const auto emptyMission = ctrl.buildActiveTrophyMissionSummaryViewModel();
    pp::require(emptyMission.has_value() &&
                    emptyMission->screenKey == "active_trophy_mission_summary" &&
                    emptyMission->rows.empty() &&
                    emptyMission->summaryLines.size() == 4u &&
                    emptyMission->summaryLines[1] == "Missions: 0" &&
                    emptyMission->summaryLines[2] == "Total trophies: 0" &&
                    emptyMission->summaryLines[3] == "No trophies recorded.",
                "trzm: empty active mission summary has expected empty text");

    // Persist a hunter with mixed-case zones/missions and blank entries.
    HunterProfileState scout;
    scout.name = "Scout";
    scout.credits = 2400;
    scout.trophies = {
        TrophyRecord{"Rex", "male", 8200, "ZoneB", "M2"},
        TrophyRecord{"raptor", "female", 410, "zoneb", "m2"},
        TrophyRecord{"Trike", "female", 6300, "ZoneA", "M1"},
        TrophyRecord{"Stego", "male", 4800, "", "   "},
    };
    pp::profile::saveProfileState(store, scout);

    const auto hunterZone = ctrl.buildHunterTrophyZoneSummaryViewModel("Scout");
    pp::require(hunterZone.has_value() &&
                    hunterZone->screenKey == "profile_trophy_zone_summary" &&
                    hunterZone->creditsBadge == "CREDIT: $2400" &&
                    hunterZone->rows.size() == 3u,
                "trzm: hunter zone summary groups into 3 zones");
    pp::require(hunterZone->summaryLines[0] == "Hunter: Scout" &&
                    hunterZone->summaryLines[1] == "Zones: 3" &&
                    hunterZone->summaryLines[2] == "Total trophies: 4",
                "trzm: hunter zone summary header counts match");
    // Alphabetical by lowercase key: unknown, zonea, zoneb.
    pp::require(hunterZone->rows[0].id == "unknown" &&
                    hunterZone->rows[0].title == "Unknown" &&
                    hunterZone->rows[0].badge == "1x" &&
                    hunterZone->rows[0].value == "4800 lbs" &&
                    hunterZone->rows[0].subtitle == "Count: 1 | Best: Stego 4800 lbs | male",
                "trzm: blank zone grouped as Unknown");
    pp::require(hunterZone->rows[1].id == "zonea" &&
                    hunterZone->rows[1].badge == "1x" &&
                    hunterZone->rows[1].previewAssetKey == "ssm:trophy_sign_trike",
                "trzm: zonea row matches Trike");
    pp::require(hunterZone->rows[2].id == "zoneb" &&
                    hunterZone->rows[2].badge == "2x" &&
                    hunterZone->rows[2].value == "8200 lbs" &&
                    hunterZone->rows[2].previewAssetKey == "ssm:trophy_sign_rex" &&
                    hunterZone->rows[2].subtitle == "Count: 2 | Best: Rex 8200 lbs | male",
                "trzm: zoneb groups mixed case and selects heaviest");

    const auto hunterMission = ctrl.buildHunterTrophyMissionSummaryViewModel("Scout");
    pp::require(hunterMission.has_value() &&
                    hunterMission->screenKey == "profile_trophy_mission_summary" &&
                    hunterMission->rows.size() == 3u,
                "trzm: hunter mission summary groups into 3 missions");
    pp::require(hunterMission->rows[0].id == "m1" &&
                    hunterMission->rows[0].badge == "1x" &&
                    hunterMission->rows[1].id == "m2" &&
                    hunterMission->rows[1].badge == "2x" &&
                    hunterMission->rows[1].value == "8200 lbs" &&
                    hunterMission->rows[2].id == "unknown" &&
                    hunterMission->rows[2].badge == "1x",
                "trzm: hunter mission rows ordered alphabetically with counts");

    // Active profile untouched by named hunter queries.
    pp::require(ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "EmptyZM",
                "trzm: active profile untouched");

    // Select Scout and verify active helpers with custom titles.
    pp::require(ctrl.selectHunter("Scout").ok, "trzm: select Scout");
    const auto activeZone = ctrl.buildActiveTrophyZoneSummaryViewModel("My Zones");
    pp::require(activeZone.has_value() &&
                    activeZone->title == "My Zones" &&
                    activeZone->rows.size() == 3u,
                "trzm: active zone summary uses custom title");
    const auto activeMission = ctrl.buildActiveTrophyMissionSummaryViewModel("My Missions");
    pp::require(activeMission.has_value() &&
                    activeMission->title == "My Missions" &&
                    activeMission->rows.size() == 3u,
                "trzm: active mission summary uses custom title");

    // Backup isolation after clearing live Scout trophies.
    pp::require(store.backupProfile("Scout", "snap_zm"), "trzm: backup Scout");
    scout.trophies.clear();
    pp::profile::saveProfileState(store, scout);

    const auto clearedZone = ctrl.buildHunterTrophyZoneSummaryViewModel("Scout");
    pp::require(clearedZone.has_value() && clearedZone->rows.empty(),
                "trzm: cleared live hunter zone summary is empty");
    const auto backupZone =
        ctrl.buildProfileBackupTrophyZoneSummaryViewModel("snap_zm", "Snap Zones");
    pp::require(backupZone.has_value() &&
                    backupZone->screenKey == "profile_backup_trophy_zone_summary" &&
                    backupZone->title == "Snap Zones" &&
                    backupZone->rows.size() == 3u,
                "trzm: backup zone summary preserved after live clear");
    const auto backupMission =
        ctrl.buildProfileBackupTrophyMissionSummaryViewModel("snap_zm", "Snap Missions");
    pp::require(backupMission.has_value() &&
                    backupMission->screenKey == "profile_backup_trophy_mission_summary" &&
                    backupMission->title == "Snap Missions" &&
                    backupMission->rows.size() == 3u,
                "trzm: backup mission summary preserved after live clear");

    // Corrupt DinoPrefs.txt in backup -> nullopt without throwing.
    root.writeTextFileAtomic(
        root.resolveNested({pp::profile::kProfileBackupsDirName, "snap_zm",
                            pp::profile::kDinoPrefsFileName}),
        "set hunter_name \"unterminated\r\n");
    pp::require(!ctrl.buildProfileBackupTrophyZoneSummaryViewModel("snap_zm").has_value(),
                "trzm: corrupt backup zone summary returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyMissionSummaryViewModel("snap_zm").has_value(),
                "trzm: corrupt backup mission summary returns nullopt");
}

void testTrophyRoomSexSummaryAndOverview() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;
    using pp::ui::TrophyRecord;

    ScopedTempDir tmp("trophy_sex_overview");
    const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // Inactive profile returns nullopt.
    pp::require(!ctrl.buildActiveTrophySexSummaryViewModel().has_value(),
                "trso: inactive active sex summary is nullopt");
    pp::require(!ctrl.buildActiveTrophyOverviewViewModel().has_value(),
                "trso: inactive active overview is nullopt");

    // Blank / whitespace / missing guards.
    pp::require(!ctrl.buildHunterTrophySexSummaryViewModel("").has_value(),
                "trso: blank hunter sex summary returns nullopt");
    pp::require(!ctrl.buildHunterTrophySexSummaryViewModel("   ").has_value(),
                "trso: whitespace hunter sex summary returns nullopt");
    pp::require(!ctrl.buildHunterTrophyOverviewViewModel("NoSuchHunter").has_value(),
                "trso: missing hunter overview returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophySexSummaryViewModel("").has_value(),
                "trso: blank backup sex summary returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyOverviewViewModel("   ").has_value(),
                "trso: whitespace backup overview returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyOverviewViewModel("NoSuchSnap").has_value(),
                "trso: missing backup overview returns nullopt");

    // Empty active profile.
    pp::require(ctrl.createHunter("EmptySO", true).ok, "trso: create EmptySO");
    const auto emptySex = ctrl.buildActiveTrophySexSummaryViewModel();
    pp::require(emptySex.has_value() &&
                    emptySex->screenKey == "active_trophy_sex_summary" &&
                    emptySex->rows.empty() &&
                    emptySex->summaryLines.size() >= 4u &&
                    emptySex->summaryLines.back() == "No trophies recorded.",
                "trso: empty active sex summary has empty state");
    const auto emptyOverview = ctrl.buildActiveTrophyOverviewViewModel();
    pp::require(emptyOverview.has_value() &&
                    emptyOverview->screenKey == "active_trophy_overview" &&
                    emptyOverview->rows.size() == 4u &&
                    emptyOverview->rows[0].id == "overview_total" &&
                    emptyOverview->rows[0].value == "0" &&
                    emptyOverview->summaryLines.back() == "No trophies recorded.",
                "trso: empty active overview has 4 zero-count rows and empty state");

    // Seed a second hunter with mixed-case sex values, blank sex, and distinct zones/missions.
    HunterProfileState scout;
    scout.name = "ScoutSO";
    scout.credits = 600;
    scout.trophies = {
        TrophyRecord{"Rex", "Male", 8200, "ZoneB", "M2"},
        TrophyRecord{"Raptor", "male", 450, "ZoneA", "M1"},
        TrophyRecord{"Trike", "female", 5100, "zoneb", "m2"},
        TrophyRecord{"Stego", "   ", 4800, "", "   "},
    };
    pp::profile::saveProfileState(store, scout, false);

    // Named hunter sex summary groups case-insensitively and picks heaviest.
    const auto hunterSex = ctrl.buildHunterTrophySexSummaryViewModel("ScoutSO");
    pp::require(hunterSex.has_value() &&
                    hunterSex->screenKey == "profile_trophy_sex_summary" &&
                    hunterSex->rows.size() == 3u &&
                    hunterSex->summaryLines.size() >= 3u &&
                    hunterSex->summaryLines[1] == "Sexes: 3" &&
                    hunterSex->summaryLines[2] == "Total trophies: 4",
                "trso: hunter sex summary header counts match");
    // Alphabetical by lowercase key: female, male, unknown.
    pp::require(hunterSex->rows[0].id == "female" &&
                    hunterSex->rows[0].badge == "1x" &&
                    hunterSex->rows[0].value == "5100 lbs",
                "trso: female row matches Trike");
    pp::require(hunterSex->rows[1].id == "male" &&
                    hunterSex->rows[1].badge == "2x" &&
                    hunterSex->rows[1].value == "8200 lbs" &&
                    hunterSex->rows[1].previewAssetKey == "ssm:trophy_sign_rex",
                "trso: male groups mixed case and selects heaviest Rex");
    pp::require(hunterSex->rows[2].id == "unknown" &&
                    hunterSex->rows[2].badge == "1x" &&
                    hunterSex->rows[2].value == "4800 lbs",
                "trso: blank sex grouped as unknown");

    // Named hunter overview reports counts + heaviest/lightest.
    const auto hunterOverview = ctrl.buildHunterTrophyOverviewViewModel("ScoutSO");
    pp::require(hunterOverview.has_value() &&
                    hunterOverview->screenKey == "profile_trophy_overview" &&
                    hunterOverview->rows.size() == 6u,
                "trso: hunter overview has 6 rows");
    pp::require(hunterOverview->rows[0].value == "4" &&
                    hunterOverview->rows[1].value == "4" &&
                    hunterOverview->rows[2].value == "3" &&
                    hunterOverview->rows[3].value == "3",
                "trso: hunter overview counts match (4 trophies, 4 species, 3 zones, 3 missions)");
    pp::require(hunterOverview->rows[4].id == "overview_heaviest" &&
                    hunterOverview->rows[4].badge == "Max" &&
                    hunterOverview->rows[4].value == "8200 lbs" &&
                    hunterOverview->rows[4].previewAssetKey == "ssm:trophy_sign_rex",
                "trso: hunter overview heaviest is Rex 8200 lbs");
    pp::require(hunterOverview->rows[5].id == "overview_lightest" &&
                    hunterOverview->rows[5].badge == "Min" &&
                    hunterOverview->rows[5].value == "450 lbs" &&
                    hunterOverview->rows[5].previewAssetKey == "ssm:trophy_sign_raptor",
                "trso: hunter overview lightest is Raptor 450 lbs");

    // Active profile untouched by named hunter queries.
    pp::require(ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "EmptySO",
                "trso: active profile untouched");

    // Select ScoutSO and verify active helpers with custom titles.
    pp::require(ctrl.selectHunter("ScoutSO").ok, "trso: select ScoutSO");
    const auto activeSex = ctrl.buildActiveTrophySexSummaryViewModel("My Sexes");
    pp::require(activeSex.has_value() &&
                    activeSex->title == "My Sexes" &&
                    activeSex->rows.size() == 3u,
                "trso: active sex summary uses custom title");
    const auto activeOverview = ctrl.buildActiveTrophyOverviewViewModel("My Overview");
    pp::require(activeOverview.has_value() &&
                    activeOverview->title == "My Overview" &&
                    activeOverview->rows.size() == 6u,
                "trso: active overview uses custom title");

    // Backup isolation after clearing live ScoutSO trophies.
    pp::require(store.backupProfile("ScoutSO", "snap_so"), "trso: backup ScoutSO");
    scout.trophies.clear();
    pp::profile::saveProfileState(store, scout);

    const auto clearedOverview = ctrl.buildHunterTrophyOverviewViewModel("ScoutSO");
    pp::require(clearedOverview.has_value() &&
                    clearedOverview->rows.size() == 4u &&
                    clearedOverview->rows[0].value == "0",
                "trso: cleared live hunter overview shows zero trophies");
    const auto backupSex =
        ctrl.buildProfileBackupTrophySexSummaryViewModel("snap_so", "Snap Sexes");
    pp::require(backupSex.has_value() &&
                    backupSex->screenKey == "profile_backup_trophy_sex_summary" &&
                    backupSex->title == "Snap Sexes" &&
                    backupSex->rows.size() == 3u,
                "trso: backup sex summary preserved after live clear");
    const auto backupOverview =
        ctrl.buildProfileBackupTrophyOverviewViewModel("snap_so", "Snap Overview");
    pp::require(backupOverview.has_value() &&
                    backupOverview->screenKey == "profile_backup_trophy_overview" &&
                    backupOverview->title == "Snap Overview" &&
                    backupOverview->rows.size() == 6u,
                "trso: backup overview preserved after live clear");

    // Corrupt DinoPrefs.txt in backup -> nullopt without throwing.
    root.writeTextFileAtomic(
        root.resolveNested({pp::profile::kProfileBackupsDirName, "snap_so",
                            pp::profile::kDinoPrefsFileName}),
        "set hunter_name \"unterminated\r\n");
    pp::require(!ctrl.buildProfileBackupTrophySexSummaryViewModel("snap_so").has_value(),
                "trso: corrupt backup sex summary returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyOverviewViewModel("snap_so").has_value(),
                "trso: corrupt backup overview returns nullopt");
}

} // namespace

static void testLoadoutEquipmentCapEnforcement() {
    using namespace pp::ui;

    CareerCatalog catalog;
    auto makeEquip = [](const char* id, const char* name, std::int64_t price) {
        StoreItem item;
        item.kind = StoreItem::Kind::Equipment;
        item.id = id;
        item.displayName = name;
        item.price = price;
        item.baseEpisode = 1;
        item.subEpisode = 1;
        return item;
    };
    catalog.equipment.push_back(makeEquip("Binoculars", "Binoculars", 50));
    catalog.equipment.push_back(makeEquip("CoverScent", "Cover Scent", 50));
    catalog.equipment.push_back(makeEquip("CallBox", "Call Box", 50));
    catalog.equipment.push_back(makeEquip("ThermalOptics", "Thermal Optics", 50));

    StoreItem weapon;
    weapon.kind = StoreItem::Kind::Weapon;
    weapon.id = "TranqPistol";
    weapon.displayName = "Tranq Pistol";
    weapon.price = 100;
    weapon.baseEpisode = 1;
    weapon.subEpisode = 1;
    catalog.weapons.push_back(weapon);

    ScopedTempDir tmp("loadout_eq_cap");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const pp::profile::SandboxProfileStore store(root);
    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    pp::require(ctrl.createHunter("CapHunter").ok, "eq_cap: createHunter");
    pp::require(ctrl.flow().transitionTo(ScreenId::ContractSelect).ok, "eq_cap: to ContractSelect");
    pp::require(ctrl.flow().transitionTo(ScreenId::LoadoutStore).ok, "eq_cap: to LoadoutStore");

    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Weapon, "TranqPistol").ok,
                "eq_cap: buy weapon");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Equipment, "Binoculars").ok,
                "eq_cap: buy 1");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Equipment, "CoverScent").ok,
                "eq_cap: buy 2");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Equipment, "CallBox").ok,
                "eq_cap: buy 3");
    pp::require(ctrl.flow().activeProfile()->equippedEquipmentIds.size() == kMaxLoadoutEquipment,
                "eq_cap: 3 equipment items equipped");

    // Re-equipping an already-equipped item is idempotent and succeeds.
    pp::require(ctrl.equipEquipmentAndSave("Binoculars", true).ok,
                "eq_cap: re-equip existing item succeeds");

    // Buying a 4th item with autoEquip=true succeeds as a purchase without exceeding cap.
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Equipment, "ThermalOptics", true).ok,
                "eq_cap: buy 4th with autoEquip still succeeds");
    pp::require(ctrl.flow().activeProfile()->ownedEquipment.count("ThermalOptics") == 1u,
                "eq_cap: 4th item owned");
    pp::require(ctrl.flow().activeProfile()->equippedEquipmentIds.size() == kMaxLoadoutEquipment &&
                    ctrl.flow().activeProfile()->equippedEquipmentIds.count("ThermalOptics") == 0u,
                "eq_cap: autoEquip respects 3-item cap");

    // Explicitly equipping a 4th distinct owned item fails with clear error and trace.
    const auto capRes = ctrl.equipEquipmentAndSave("ThermalOptics", true);
    pp::require(!capRes.ok, "eq_cap: 4th equip rejected");
    pp::require(capRes.error == "cannot equip more than 3 equipment items",
                "eq_cap: expected error text");
    pp::require(ctrl.lastStatusMessage() == capRes.error,
                "eq_cap: status synced on cap failure");
    pp::require(!trace.entries().empty() &&
                    trace.entries().back().actionId == "equip_equipment" &&
                    !trace.entries().back().ok,
                "eq_cap: trace records cap failure");

    // View model displays N/3 and locks owned-but-unequipped equipment rows only.
    const auto vm = buildLoadoutStoreView(ctrl.flow(), catalog);
    bool hasGearRatio = false;
    for (const auto& line : vm.summaryLines) {
        if (line == "Equipped gear: 3/3") hasGearRatio = true;
    }
    pp::require(hasGearRatio, "eq_cap: summary shows Equipped gear: 3/3");
    const auto* thermalRow = vm.findRow("ThermalOptics");
    const auto* binocRow = vm.findRow("Binoculars");
    const auto* weaponRow = vm.findRow("TranqPistol");
    pp::require(thermalRow != nullptr && thermalRow->locked &&
                    thermalRow->lockReason == "Max 3 equipment items equipped.",
                "eq_cap: unequipped owned equipment locked at cap");
    pp::require(binocRow != nullptr && !binocRow->locked && binocRow->selected,
                "eq_cap: equipped equipment remains unlocked");
    pp::require(weaponRow != nullptr && !weaponRow->locked,
                "eq_cap: weapon row not locked by equipment cap");

    // Unequipping one frees a slot so the 4th item can be equipped and persisted.
    pp::require(ctrl.equipEquipmentAndSave("CallBox", false).ok, "eq_cap: unequip CallBox");
    pp::require(ctrl.equipEquipmentAndSave("ThermalOptics", true).ok,
                "eq_cap: equip ThermalOptics after freeing slot");
    const auto reloaded = pp::profile::loadProfileState(store, "CapHunter");
    pp::require(reloaded.has_value() &&
                    reloaded->equippedEquipmentIds.size() == kMaxLoadoutEquipment &&
                    reloaded->equippedEquipmentIds.count("ThermalOptics") == 1u &&
                    reloaded->equippedEquipmentIds.count("CallBox") == 0u,
                "eq_cap: updated 3-item loadout persisted");
}

void testMultiWeaponLoadoutSlots() {
    using namespace pp::ui;

    CareerCatalog catalog;
    pp::ui::ContractEntry contract;
    contract.objectName = "Mission11";
    contract.displayName = "Starter Hunt";
    contract.mapName = "cretaceous13.zon";
    contract.rewardCredits = 300;
    catalog.contracts.push_back(contract);

    auto makeWeapon = [](std::string id, std::string name) {
        StoreItem item;
        item.kind = StoreItem::Kind::Weapon;
        item.id = std::move(id);
        item.displayName = std::move(name);
        item.price = 100;
        item.baseEpisode = 1;
        item.subEpisode = 1;
        return item;
    };
    catalog.weapons.push_back(makeWeapon("TranqPistol", "Tranq Pistol"));
    catalog.weapons.push_back(makeWeapon("Rifle308", ".308 Rifle"));
    catalog.weapons.push_back(makeWeapon("Shotgun", "Shotgun"));

    StoreItem eq;
    eq.kind = StoreItem::Kind::Equipment;
    eq.id = "Binoculars";
    eq.displayName = "Binoculars";
    eq.price = 50;
    eq.baseEpisode = 1;
    eq.subEpisode = 1;
    catalog.equipment.push_back(eq);

    ScopedTempDir tmp("multi_weapon");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const pp::profile::SandboxProfileStore store(root);
    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    pp::require(ctrl.createHunter("DualWielder").ok, "mw: createHunter");
    pp::require(ctrl.flow().transitionTo(ScreenId::ContractSelect).ok, "mw: to ContractSelect");
    pp::require(ctrl.selectContract("Mission11").ok, "mw: select Mission11");
    pp::require(ctrl.flow().transitionTo(ScreenId::LoadoutStore).ok, "mw: to LoadoutStore");

    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Weapon, "TranqPistol", false).ok,
                "mw: buy TranqPistol");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Weapon, "Rifle308", false).ok,
                "mw: buy Rifle308");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Weapon, "Shotgun", false).ok,
                "mw: buy Shotgun");
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Equipment, "Binoculars", false).ok,
                "mw: buy Binoculars");

    // Equip 2 weapons via equipWeaponSlotAndSave.
    pp::require(ctrl.equipWeaponSlotAndSave("TranqPistol", true).ok, "mw: equip slot 1");
    pp::require(ctrl.equipWeaponSlotAndSave("Rifle308", true).ok, "mw: equip slot 2");
    pp::require(ctrl.flow().activeProfile()->equippedWeaponId == "TranqPistol" &&
                    ctrl.flow().activeProfile()->equippedWeaponIds.size() == kMaxLoadoutWeapons,
                "mw: primary and secondary slots populated");

    // Idempotent re-equip of already-equipped weapon succeeds.
    pp::require(ctrl.equipWeaponSlotAndSave("Rifle308", true).ok,
                "mw: idempotent re-equip succeeds");

    // Equipping a 3rd distinct owned weapon fails with clear error and trace.
    const auto capRes = ctrl.equipWeaponSlotAndSave("Shotgun", true);
    pp::require(!capRes.ok && capRes.error == "cannot equip more than 2 weapons",
                "mw: 3rd weapon rejected");
    pp::require(ctrl.lastStatusMessage() == capRes.error, "mw: status synced on cap failure");
    pp::require(!trace.entries().empty() &&
                    trace.entries().back().actionId == "equip_weapon_slot" &&
                    !trace.entries().back().ok,
                "mw: trace records weapon cap failure");

    // View model shows 2/2 and locks owned-but-unequipped weapons only.
    const auto vm = buildLoadoutStoreView(ctrl.flow(), catalog);
    bool hasWeaponRatio = false;
    for (const auto& line : vm.summaryLines) {
        if (line == "Equipped weapons: 2/2") hasWeaponRatio = true;
    }
    pp::require(hasWeaponRatio, "mw: summary shows Equipped weapons: 2/2");
    const auto* shotgunRow = vm.findRow("Shotgun");
    const auto* rifleRow = vm.findRow("Rifle308");
    const auto* binocRow = vm.findRow("Binoculars");
    pp::require(shotgunRow != nullptr && shotgunRow->locked &&
                    shotgunRow->lockReason == "Max 2 weapons equipped.",
                "mw: unequipped owned weapon locked at cap");
    pp::require(rifleRow != nullptr && !rifleRow->locked && rifleRow->selected,
                "mw: secondary equipped weapon unlocked and selected");
    pp::require(binocRow != nullptr && !binocRow->locked,
                "mw: equipment row not locked by weapon cap");

    // equipWeapon() on already-equipped secondary swaps primary/secondary slots.
    pp::require(ctrl.equipWeaponAndSave("Rifle308").ok, "mw: swap primary to Rifle308");
    pp::require(ctrl.flow().activeProfile()->equippedWeaponId == "Rifle308" &&
                    ctrl.flow().activeProfile()->equippedWeaponIds.size() == 2u &&
                    ctrl.flow().activeProfile()->equippedWeaponIds[0] == "Rifle308" &&
                    ctrl.flow().activeProfile()->equippedWeaponIds[1] == "TranqPistol",
                "mw: swap keeps both weapons in new order");

    // Briefing and SessionBridge carry both primary and secondary weapons.
    pp::require(ctrl.flow().enterHuntBriefing().ok, "mw: enter briefing");
    const auto briefVm = buildHuntBriefingView(ctrl.flow());
    const auto* primRow = briefVm.findRow("weapon");
    const auto* secRow = briefVm.findRow("TranqPistol");
    pp::require(primRow != nullptr && primRow->title == "Rifle308" &&
                    secRow != nullptr && secRow->subtitle == "Secondary Weapon",
                "mw: briefing view shows primary and secondary weapons");
    const auto desc = ctrl.buildLaunchDescriptor();
    pp::require(desc.has_value() && desc->weaponId == "Rifle308" &&
                    desc->equippedWeaponIds.size() == 2u &&
                    desc->equippedWeaponIds[0] == "Rifle308" &&
                    desc->equippedWeaponIds[1] == "TranqPistol",
                "mw: launch descriptor carries ordered weapon slots");

    // Persistence round-trip preserves order.
    const auto reloaded = pp::profile::loadProfileState(store, "DualWielder");
    pp::require(reloaded.has_value() &&
                    reloaded->equippedWeaponId == "Rifle308" &&
                    reloaded->equippedWeaponIds.size() == 2u &&
                    reloaded->equippedWeaponIds[0] == "Rifle308" &&
                    reloaded->equippedWeaponIds[1] == "TranqPistol",
                "mw: ordered weapon slots persisted");

    // Unequipping primary promotes secondary.
    pp::require(ctrl.equipWeaponSlotAndSave("Rifle308", false).ok, "mw: unequip primary");
    pp::require(ctrl.flow().activeProfile()->equippedWeaponId == "TranqPistol" &&
                    ctrl.flow().activeProfile()->equippedWeaponIds.size() == 1u &&
                    ctrl.flow().activeProfile()->equippedWeaponIds[0] == "TranqPistol",
                "mw: unequipping primary promotes secondary");

    // Legacy save with only equipped_weapon populates equippedWeaponIds on load.
    auto legacyPrefs = store.loadDinoPrefs("DualWielder");
    pp::require(legacyPrefs.has_value(), "mw: load legacy DinoPrefs");
    pp::profile::upsertSetRecord(*legacyPrefs, "equipped_weapons", "", true);
    pp::profile::upsertSetRecord(*legacyPrefs, "equipped_weapon", "Shotgun", true);
    store.saveDinoPrefs("DualWielder", *legacyPrefs);
    const auto legacyLoaded = pp::profile::loadProfileState(store, "DualWielder");
    pp::require(legacyLoaded.has_value() &&
                    legacyLoaded->equippedWeaponId == "Shotgun" &&
                    legacyLoaded->equippedWeaponIds.size() == 1u &&
                    legacyLoaded->equippedWeaponIds[0] == "Shotgun",
                "mw: legacy single-weapon save backfills equippedWeaponIds");
}

void testLoadoutStoreDispatchActions() {
    using namespace pp::ui;

    CareerCatalog catalog;
    ContractEntry c;
    c.objectName = "Mission11";
    c.displayName = "Dispatch Hunt";
    c.mapName = "cretaceous13.zon";
    c.requiredBaseEpisode = 1;
    c.requiredSubEpisode = 1;
    c.rewardCredits = 250;
    catalog.contracts.push_back(c);

    auto makeWeapon = [](const char* id, const char* name) {
        StoreItem item;
        item.kind = StoreItem::Kind::Weapon;
        item.id = id;
        item.displayName = name;
        item.price = 100;
        item.baseEpisode = 1;
        item.subEpisode = 1;
        return item;
    };
    auto makeEquip = [](const char* id, const char* name) {
        StoreItem item;
        item.kind = StoreItem::Kind::Equipment;
        item.id = id;
        item.displayName = name;
        item.price = 50;
        item.baseEpisode = 1;
        item.subEpisode = 1;
        return item;
    };
    catalog.weapons.push_back(makeWeapon("TranqPistol", "Tranq Pistol"));
    catalog.weapons.push_back(makeWeapon("Rifle308", ".308 Rifle"));
    catalog.weapons.push_back(makeWeapon("Shotgun", "Shotgun"));
    catalog.equipment.push_back(makeEquip("Binoculars", "Binoculars"));
    catalog.equipment.push_back(makeEquip("CoverScent", "Cover Scent"));
    catalog.equipment.push_back(makeEquip("CallBox", "Call Box"));
    catalog.equipment.push_back(makeEquip("Radar", "Radar"));

    ScopedTempDir tmp("loadout_dispatch");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const pp::profile::SandboxProfileStore store(root);
    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    pp::require(ctrl.createHunter("DispatchHunter").ok, "ld: createHunter");
    pp::require(ctrl.flow().transitionTo(ScreenId::ContractSelect).ok, "ld: to ContractSelect");

    // Loadout dispatch shortcuts must not fire outside LoadoutStore.
    const auto offScreenRes = ctrl.dispatchAction("buy_weapon", "TranqPistol");
    pp::require(!offScreenRes.ok &&
                    offScreenRes.error.find("unknown action") != std::string::npos,
                "ld: buy_weapon rejected outside LoadoutStore");

    pp::require(ctrl.selectContract("Mission11").ok, "ld: select Mission11");
    pp::require(ctrl.flow().transitionTo(ScreenId::LoadoutStore).ok, "ld: to LoadoutStore");

    // Buy weapons and verify single trace entry per action (no double-recording).
    const std::size_t beforeBuyW1 = trace.entries().size();
    pp::require(ctrl.dispatchAction("buy_weapon", "TranqPistol").ok, "ld: buy TranqPistol");
    pp::require(trace.entries().size() == beforeBuyW1 + 1u &&
                    trace.entries().back().actionId == "purchase_item" &&
                    trace.entries().back().ok,
                "ld: buy_weapon records single purchase_item trace");
    pp::require(ctrl.flow().activeProfile()->equippedWeaponId == "TranqPistol",
                "ld: buy_weapon auto-equips first weapon");

    pp::require(ctrl.dispatchAction("buy_weapon", "Rifle308").ok, "ld: buy Rifle308");
    pp::require(ctrl.dispatchAction("buy_weapon", "Shotgun").ok, "ld: buy Shotgun");
    pp::require(ctrl.flow().activeProfile()->equippedWeaponId == "Shotgun",
                "ld: buy_weapon auto-equips latest purchased weapon into primary slot");
    pp::require(ctrl.dispatchAction("unequip_weapon_slot", "Shotgun").ok,
                "ld: unequip auto-equipped Shotgun before slot test");

    // Equip weapon slots via dispatchAction.
    const std::size_t beforeSlot1 = trace.entries().size();
    pp::require(ctrl.dispatchAction("equip_weapon_slot", "TranqPistol").ok, "ld: equip slot TranqPistol");
    pp::require(trace.entries().size() == beforeSlot1 + 1u &&
                    trace.entries().back().actionId == "equip_weapon_slot",
                "ld: equip_weapon_slot records single trace");
    pp::require(ctrl.dispatchAction("equip_weapon_slot", "Rifle308").ok, "ld: equip slot Rifle308");

    const auto wCapRes = ctrl.dispatchAction("equip_weapon_slot", "Shotgun");
    pp::require(!wCapRes.ok && wCapRes.error == "cannot equip more than 2 weapons",
                "ld: 3rd weapon rejected via dispatchAction");
    pp::require(ctrl.lastStatusMessage() == wCapRes.error, "ld: status synced on weapon cap error");

    // Swap primary weapon via equip_weapon.
    const std::size_t beforeSwap = trace.entries().size();
    pp::require(ctrl.dispatchAction("equip_weapon", "Rifle308").ok, "ld: swap primary via dispatch");
    pp::require(trace.entries().size() == beforeSwap + 1u &&
                    trace.entries().back().actionId == "equip_weapon",
                "ld: equip_weapon records single trace");
    pp::require(ctrl.flow().activeProfile()->equippedWeaponId == "Rifle308" &&
                    ctrl.flow().activeProfile()->equippedWeaponIds.size() == 2u &&
                    ctrl.flow().activeProfile()->equippedWeaponIds[1] == "TranqPistol",
                "ld: swap keeps both slots ordered");

    // Unequip primary via unequip_weapon_slot promotes secondary.
    const std::size_t beforeUnequipW = trace.entries().size();
    pp::require(ctrl.dispatchAction("unequip_weapon_slot", "Rifle308").ok, "ld: unequip primary");
    pp::require(trace.entries().size() == beforeUnequipW + 1u &&
                    trace.entries().back().actionId == "unequip_weapon_slot",
                "ld: unequip_weapon_slot records single trace");
    pp::require(ctrl.flow().activeProfile()->equippedWeaponId == "TranqPistol" &&
                    ctrl.flow().activeProfile()->equippedWeaponIds.size() == 1u,
                "ld: unequip_weapon_slot promotes secondary");

    // Buy equipment (first 3 auto-equip; 4th is owned but blocked from auto-equip at cap).
    pp::require(ctrl.dispatchAction("buy_equipment", "Binoculars").ok, "ld: buy Binoculars");
    pp::require(ctrl.dispatchAction("buy_equipment", "CoverScent").ok, "ld: buy CoverScent");
    pp::require(ctrl.dispatchAction("buy_equipment", "CallBox").ok, "ld: buy CallBox");
    pp::require(ctrl.dispatchAction("buy_equipment", "Radar").ok, "ld: buy Radar");
    pp::require(ctrl.flow().activeProfile()->equippedEquipmentIds.size() == kMaxLoadoutEquipment &&
                    ctrl.flow().activeProfile()->equippedEquipmentIds.count("Radar") == 0u,
                "ld: buy_equipment auto-equips up to cap of 3");

    const auto eCapRes = ctrl.dispatchAction("equip_equipment", "Radar");
    pp::require(!eCapRes.ok && eCapRes.error == "cannot equip more than 3 equipment items",
                "ld: 4th equipment rejected via dispatchAction");
    pp::require(ctrl.lastStatusMessage() == eCapRes.error, "ld: status synced on equip cap error");

    const std::size_t beforeUnequipEq = trace.entries().size();
    pp::require(ctrl.dispatchAction("unequip_equipment", "CoverScent").ok, "ld: unequip CoverScent");
    pp::require(trace.entries().size() == beforeUnequipEq + 1u &&
                    trace.entries().back().actionId == "unequip_equipment",
                "ld: unequip_equipment records single trace");
    pp::require(ctrl.dispatchAction("equip_equipment", "Radar").ok, "ld: equip Radar after unequip");

    // Persistence round-trip confirms dispatched mutations were saved.
    const auto reloaded = pp::profile::loadProfileState(store, "DispatchHunter");
    pp::require(reloaded.has_value() &&
                    reloaded->equippedWeaponId == "TranqPistol" &&
                    reloaded->equippedWeaponIds.size() == 1u &&
                    reloaded->equippedEquipmentIds.size() == 3u &&
                    reloaded->equippedEquipmentIds.count("Radar") == 1u &&
                    reloaded->equippedEquipmentIds.count("CoverScent") == 0u,
                "ld: dispatched loadout mutations persisted");
}

void testSaveLastMissionDispatchAction() {
    using namespace pp::ui;

    CareerCatalog catalog;
    ContractEntry c1;
    c1.objectName = "Mission11";
    c1.displayName = "First Hunt";
    c1.requiredBaseEpisode = 1;
    c1.requiredSubEpisode = 1;
    c1.mapName = "Zone1";
    c1.rewardCredits = 100;
    catalog.contracts.push_back(c1);

    ScopedTempDir tmp("save_last_mission_dispatch");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const pp::profile::SandboxProfileStore store(root);
    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    // Must not fire outside ContractSelect.
    const auto mainRes = ctrl.dispatchAction("save_last_mission", "Mission11");
    pp::require(!mainRes.ok &&
                    mainRes.error.find("unknown action") != std::string::npos,
                "slm: rejected on MainMenu");

    pp::require(ctrl.createHunter("MissionDispatchHunter").ok, "slm: createHunter");
    pp::require(ctrl.flow().transitionTo(ScreenId::ContractSelect).ok, "slm: to ContractSelect");

    // Persist mission name via dispatchAction with single trace entry.
    const std::size_t beforeSave = trace.entries().size();
    const auto saveRes = ctrl.dispatchAction("save_last_mission", "Mission11");
    pp::require(saveRes.ok, "slm: save_last_mission succeeded");
    pp::require(trace.entries().size() == beforeSave + 1u &&
                    trace.entries().back().actionId == "save_last_mission" &&
                    trace.entries().back().payload == "Mission11" &&
                    trace.entries().back().ok,
                "slm: single save_last_mission trace recorded");
    pp::require(ctrl.loadLastMission() == "Mission11", "slm: loadLastMission matches");
    pp::require(ctrl.lastStatusMessage() == "Saved last mission Mission11",
                "slm: status updated on save");

    // Whitespace-only payload clears last_mission.
    const std::size_t beforeClear = trace.entries().size();
    const auto clearRes = ctrl.dispatchAction("save_last_mission", "   \t  ");
    pp::require(clearRes.ok, "slm: whitespace clear succeeded");
    pp::require(trace.entries().size() == beforeClear + 1u &&
                    trace.entries().back().actionId == "save_last_mission" &&
                    trace.entries().back().payload.empty() &&
                    trace.entries().back().ok,
                "slm: whitespace clear records normalized empty payload");
    pp::require(ctrl.loadLastMission().empty(), "slm: loadLastMission cleared");
    pp::require(ctrl.lastStatusMessage() == "Cleared last mission",
                "slm: status updated on clear");

    // Corrupt config.cfg propagates failure, syncs status, and records failed trace.
    const auto cfgPath = root.resolveChild(pp::profile::kConfigFileName);
    root.writeTextFileAtomic(cfgPath, "set last_mission\n");
    const std::size_t beforeFail = trace.entries().size();
    const auto failRes = ctrl.dispatchAction("save_last_mission", "Mission11");
    pp::require(!failRes.ok, "slm: corrupt config.cfg fails");
    pp::require(ctrl.lastStatusMessage() == failRes.error, "slm: status synced on failure");
    pp::require(trace.entries().size() == beforeFail + 1u &&
                    trace.entries().back().actionId == "save_last_mission" &&
                    !trace.entries().back().ok,
                "slm: failed save_last_mission traced");
}

void testSelectLastMissionAndStoreUiHelpers() {
    using namespace pp::ui;

    // Authentic loadout prompt strings & UI stat bar formatter.
    pp::require(kRequireWeaponToContinuePrompt == "You must select a weapon to continue.",
                "store ui: require weapon prompt matches binary");
    pp::require(kChooseTwoWeaponsPrompt == "Choose any two weapons to take on the hunt.",
                "store ui: two weapons prompt matches binary");
    pp::require(kChooseThreeEquipmentPrompt ==
                    "Choose any three equipment items to take on the hunt.",
                "store ui: three equipment prompt matches binary");

    StoreItem emptyItem;
    pp::require(formatStoreItemStats(emptyItem).empty(),
                "store ui: zero bars format to empty string");

    StoreItem partialItem;
    partialItem.uiStunBar = 4;
    partialItem.uiAmmoBar = 10;
    pp::require(formatStoreItemStats(partialItem) == "Stun: 4 / Ammo: 10",
                "store ui: stun and ammo bars formatted");

    StoreItem fullItem;
    fullItem.uiRangeBar = 7;
    fullItem.uiStunBar = 5;
    fullItem.uiAmmoBar = 8;
    pp::require(formatStoreItemStats(fullItem) == "Range: 7 / Stun: 5 / Ammo: 8",
                "store ui: range stun and ammo bars formatted");

    CareerCatalog catalog;
    ContractEntry c1;
    c1.objectName = "Mission11";
    c1.displayName = "First Hunt";
    c1.requiredBaseEpisode = 1;
    c1.requiredSubEpisode = 1;
    c1.mapName = "Zone1";
    c1.rewardCredits = 100;
    catalog.contracts.push_back(c1);

    ContractEntry c2;
    c2.objectName = "Mission21";
    c2.displayName = "Locked Hunt";
    c2.requiredBaseEpisode = 2;
    c2.requiredSubEpisode = 1;
    c2.mapName = "Zone2";
    c2.rewardCredits = 250;
    catalog.contracts.push_back(c2);

    ScopedTempDir tmp("select_last_mission");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const pp::profile::SandboxProfileStore store(root);
    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    // Must not fire outside ContractSelect.
    const auto mainRes = ctrl.dispatchAction("select_last_mission");
    pp::require(!mainRes.ok && mainRes.error.find("unknown action") != std::string::npos,
                "selm: rejected on MainMenu");

    pp::require(ctrl.createHunter("SelectLastHunter").ok, "selm: createHunter");
    pp::require(ctrl.flow().transitionTo(ScreenId::ContractSelect).ok, "selm: to ContractSelect");

    // Empty / unset last_mission fails cleanly with single trace entry.
    const std::size_t beforeEmpty = trace.entries().size();
    const auto emptyRes = ctrl.selectLastMission();
    pp::require(!emptyRes.ok && emptyRes.error == "no last mission saved",
                "selm: empty last_mission fails cleanly");
    pp::require(ctrl.lastStatusMessage() == emptyRes.error, "selm: status synced on empty");
    pp::require(trace.entries().size() == beforeEmpty + 1u &&
                    trace.entries().back().actionId == "select_last_mission" &&
                    !trace.entries().back().ok,
                "selm: empty failure traced once");

    // Whitespace-only last_mission normalized to empty and rejected.
    pp::require(ctrl.saveLastMission("   \t ").ok, "selm: clear with whitespace");
    const auto wsRes = ctrl.selectLastMission();
    pp::require(!wsRes.ok && wsRes.error == "no last mission saved",
                "selm: whitespace last_mission fails cleanly");

    // Episode-gated saved mission fails when enforceEpisodeGate is true.
    pp::require(ctrl.saveLastMission("Mission21").ok, "selm: save locked mission");
    const auto lockedRes = ctrl.dispatchAction("select_last_mission");
    pp::require(!lockedRes.ok, "selm: locked mission rejected by episode gate");
    pp::require(!ctrl.flow().selectedContract().has_value(), "selm: locked mission not selected");

    // Unlocked saved mission succeeds via dispatchAction with single trace entry.
    pp::require(ctrl.saveLastMission("Mission11").ok, "selm: save unlocked mission");
    const std::size_t beforeOk = trace.entries().size();
    const auto okRes = ctrl.dispatchAction("select_last_mission");
    pp::require(okRes.ok, "selm: unlocked dispatch succeeded");
    pp::require(ctrl.flow().selectedContract().has_value() &&
                    ctrl.flow().selectedContract()->objectName == "Mission11",
                "selm: selectedContract updated");
    pp::require(ctrl.lastStatusMessage() == "Selected last mission Mission11",
                "selm: status updated on select");
    pp::require(trace.entries().size() == beforeOk + 1u &&
                    trace.entries().back().actionId == "select_last_mission" &&
                    trace.entries().back().payload == "Mission11" &&
                    trace.entries().back().ok,
                "selm: single select_last_mission trace recorded");

    // Corrupt config.cfg propagates failure cleanly.
    const auto cfgPath = root.resolveChild(pp::profile::kConfigFileName);
    root.writeTextFileAtomic(cfgPath, "set last_mission\n");
    const std::size_t beforeCorrupt = trace.entries().size();
    const auto corruptRes = ctrl.selectLastMission();
    pp::require(!corruptRes.ok, "selm: corrupt config.cfg fails");
    pp::require(ctrl.lastStatusMessage() == corruptRes.error, "selm: status synced on corrupt");
    pp::require(trace.entries().size() == beforeCorrupt + 1u &&
                    trace.entries().back().actionId == "select_last_mission" &&
                    !trace.entries().back().ok,
                "selm: corrupt failure traced once");
}

void testAuthenticUiTooltipsAndLabels() {
    using namespace pp::ui;

    // Verify authentic UI strings cited from _local_disasm/strings_gameplay.txt.
    pp::require(kNewHunterLabel == "New Hunter", "tip: kNewHunterLabel");
    pp::require(kCurrentTrophiesLabel == "Current Trophies", "tip: kCurrentTrophiesLabel");
    pp::require(kChooseWeaponsTitle == "Choose Weapons", "tip: kChooseWeaponsTitle");
    pp::require(kChooseMissionTitle == "Choose Mission", "tip: kChooseMissionTitle");
    pp::require(kRandomHuntLabel == "Random Hunt", "tip: kRandomHuntLabel");
    pp::require(kTrophyHuntLabel == "Trophy Hunt", "tip: kTrophyHuntLabel");
    pp::require(kNeedMoreMoneyPrompt == "You need more money to buy this item.",
                "tip: kNeedMoreMoneyPrompt");

    // contractRowTooltip covers standard, random, and trophy contracts.
    ContractEntry stdContract;
    stdContract.objectName = "Mission11";
    pp::require(contractRowTooltip(stdContract) == kChooseMissionTip,
                "tip: standard contract tooltip");
    ContractEntry randContract;
    randContract.objectName = "Random1";
    randContract.isRandom = true;
    pp::require(contractRowTooltip(randContract) == kRandomMissionTip,
                "tip: random contract tooltip");
    ContractEntry trophyContract;
    trophyContract.objectName = "Trophy1";
    trophyContract.isTrophyHunt = true;
    pp::require(contractRowTooltip(trophyContract) == kTrophyMissionTip,
                "tip: trophy contract tooltip");

    // ScreenAction::tooltip populated across MainMenu, ProfileSelect, ContractSelect, LoadoutStore.
    CareerCatalog catalog;
    catalog.contracts.push_back(stdContract);
    CareerFlow flow;

    const auto mainVm = buildMainMenuView(flow);
    pp::require(mainVm.findAction("profiles")->tooltip == kMainMenuProfilesTip,
                "tip: MainMenu profiles tooltip");
    pp::require(mainVm.findAction("contracts")->tooltip == kMainMenuContractsTip,
                "tip: MainMenu contracts tooltip");
    pp::require(mainVm.findAction("trophy_room")->tooltip == kMainMenuTrophiesTip,
                "tip: MainMenu trophy_room tooltip");

    const auto profVm = buildProfileSelectView({"Alice"}, "Alice", "Alice");
    pp::require(profVm.findAction("create")->tooltip == kProfileCreateTip,
                "tip: ProfileSelect create tooltip");
    pp::require(profVm.findAction("delete")->tooltip == kProfileDeleteTip,
                "tip: ProfileSelect delete tooltip");
    pp::require(profVm.findAction("continue")->tooltip == kMainMenuContractsTip,
                "tip: ProfileSelect continue tooltip");
    pp::require(profVm.findAction("back")->tooltip == kReturnToMainMenuTip,
                "tip: ProfileSelect back tooltip");

    const auto contractVm = buildContractSelectView(flow, catalog, false);
    pp::require(contractVm.findAction("briefing")->tooltip == kHuntTip,
                "tip: ContractSelect briefing tooltip");
    pp::require(contractVm.findAction("trophy_room")->tooltip == kMainMenuTrophiesTip,
                "tip: ContractSelect trophy_room tooltip");
    pp::require(contractVm.findAction("back")->tooltip == kReturnToTheMainMenuTip,
                "tip: ContractSelect back tooltip");

    const auto storeVm = buildLoadoutStoreView(flow, catalog);
    pp::require(storeVm.findAction("briefing")->tooltip == kHuntTip,
                "tip: LoadoutStore briefing tooltip");
    pp::require(storeVm.findAction("back")->tooltip == kReturnToChooseMissionTip,
                "tip: LoadoutStore back tooltip");

    // Additional authentic labels/prompts and mainMenuUpsellAssetKey.
    pp::require(kNewHunterUpperLabel == "NEW HUNTER", "tip: kNewHunterUpperLabel");
    pp::require(kCreditsTitle == "Credits", "tip: kCreditsTitle");
    pp::require(kRandomHuntSubtitle == "Hunt dinos for profit", "tip: kRandomHuntSubtitle");
    pp::require(kLoadingProgressText == "Loading...", "tip: kLoadingProgressText");
    pp::require(kMissionCompleteBonusPrompt ==
                    "Complete, take more trophies for extra earnings.",
                "tip: kMissionCompleteBonusPrompt");
    pp::require(kSettingsApplyTip == "Apply changes and exit to the main menu.",
                "tip: kSettingsApplyTip");
    pp::require(kSettingsCancelTip == "Cancel changes and exit to the main menu.",
                "tip: kSettingsCancelTip");

    pp::require(mainMenuUpsellAssetKey(0).empty(), "upsell: ep 0 empty");
    pp::require(mainMenuUpsellAssetKey(1) == "main_menu:pp_upsell_for_e1", "upsell: ep 1");
    pp::require(mainMenuUpsellAssetKey(4) == "main_menu:pp_upsell_for_e4", "upsell: ep 4");
    pp::require(mainMenuUpsellAssetKey(5).empty(), "upsell: ep 5 empty");

    // Random hunt contract row falls back to kRandomHuntSubtitle when mapName is blank.
    catalog.contracts.push_back(randContract);
    const auto randContractVm = buildContractSelectView(flow, catalog, false);
    const auto* randRow = randContractVm.findRow("Random1");
    pp::require(randRow && randRow->subtitle == kRandomHuntSubtitle,
                "tip: random hunt subtitle fallback");

    // Tooltips on remaining screens: HuntBriefing, Loading, InHunt, Credits,
    // PostHuntSummary (empty + succeeded), TrophyRoom, Dinopedia, Settings.
    const auto briefEmptyVm = buildHuntBriefingView(flow);
    pp::require(briefEmptyVm.findAction("back")->tooltip == kReturnToChooseMissionTip,
                "tip: HuntBriefing empty back tooltip");

    const auto loadVm = buildLoadingView(flow);
    pp::require(loadVm.title == kLoadingProgressText, "tip: Loading title");
    pp::require(loadVm.findAction("cancel")->tooltip == kReturnToChooseMissionTip,
                "tip: Loading cancel tooltip");

    const auto inHuntVm = buildInHuntView(flow);
    pp::require(inHuntVm.findAction("main_menu")->tooltip == kReturnToMainMenuTip,
                "tip: InHunt main_menu tooltip");

    const auto creditsVm = buildCreditsView();
    pp::require(creditsVm.title == kCreditsTitle, "tip: Credits title");
    pp::require(creditsVm.findAction("back")->tooltip == kReturnToMainMenuTip,
                "tip: Credits back tooltip");

    const auto postEmptyVm = buildPostHuntSummaryView(flow);
    pp::require(postEmptyVm.findAction("main_menu")->tooltip == kReturnToMainMenuTip,
                "tip: PostHuntSummary empty main_menu tooltip");

    CareerFlow winFlow;
    HunterProfileState winProfile;
    winProfile.name = "Winner";
    winProfile.credits = 100;
    winProfile.ownedWeapons.insert("Rifle");
    winProfile.equippedWeaponId = "Rifle";
    winProfile.equippedWeaponIds = {"Rifle"};
    pp::require(winFlow.selectProfile(winProfile).ok, "tip: selectProfile Winner");
    pp::require(winFlow.transitionTo(ScreenId::ContractSelect).ok, "tip: to ContractSelect");
    pp::require(winFlow.selectContract(catalog, "Mission11").ok, "tip: selectContract Mission11");
    pp::require(winFlow.enterHuntBriefing().ok, "tip: enterHuntBriefing");
    pp::require(winFlow.transitionTo(ScreenId::Loading).ok, "tip: to Loading");
    pp::require(winFlow.transitionTo(ScreenId::InHunt).ok, "tip: to InHunt");
    PostHuntOutcome winOutcome;
    winOutcome.succeeded = true;
    winOutcome.missionObjectName = "Mission11";
    winOutcome.prizeMoney = 250;
    winOutcome.elapsedSeconds = 42;
    pp::require(winFlow.finishHunt(winOutcome).ok, "tip: finishHunt");
    const auto postWinVm = buildPostHuntSummaryView(winFlow);
    pp::require(!postWinVm.summaryLines.empty() &&
                    postWinVm.summaryLines[0] == kMissionCompleteBonusPrompt,
                "tip: PostHuntSummary win bonus prompt");
    pp::require(postWinVm.findAction("trophy_room")->tooltip == kMainMenuTrophiesTip,
                "tip: PostHuntSummary trophy_room tooltip");
    pp::require(postWinVm.findAction("contracts")->tooltip == kMainMenuContractsTip,
                "tip: PostHuntSummary contracts tooltip");
    pp::require(postWinVm.findAction("main_menu")->tooltip == kReturnToMainMenuTip,
                "tip: PostHuntSummary main_menu tooltip");

    TrophyRoomGallery gallery;
    const auto trophyVm = buildTrophyRoomView(gallery);
    pp::require(trophyVm.findAction("contracts")->tooltip == kMainMenuContractsTip,
                "tip: TrophyRoom contracts tooltip");
    pp::require(trophyVm.findAction("main_menu")->tooltip == kReturnToMainMenuTip,
                "tip: TrophyRoom main_menu tooltip");

    DinopediaCatalog dinoCat;
    const auto dinoVm = buildDinopediaView(dinoCat);
    pp::require(dinoVm.findAction("trophy_room")->tooltip == kMainMenuTrophiesTip,
                "tip: Dinopedia trophy_room tooltip");
    pp::require(dinoVm.findAction("main_menu")->tooltip == kReturnToMainMenuTip,
                "tip: Dinopedia main_menu tooltip");

    SettingsSnapshot settings;
    const auto settingsVm = buildSettingsView(settings);
    pp::require(settingsVm.findAction("save_settings")->tooltip == kSettingsApplyTip,
                "tip: Settings save tooltip");
    pp::require(settingsVm.findAction("back")->tooltip == kSettingsCancelTip,
                "tip: Settings back tooltip");
}

void testRowTooltipsStoreStatsAndLoadLastHunterShortcut() {
    using namespace pp::ui;

    // 1. ContractSelect row tooltips wired via contractRowTooltip().
    CareerCatalog catalog;
    ContractEntry normal;
    normal.objectName = "Mission11";
    normal.displayName = "Normal Mission";
    normal.mapName = "Zone1";
    normal.requiredBaseEpisode = 1;
    normal.requiredSubEpisode = 1;
    ContractEntry rand;
    rand.objectName = "Random1";
    rand.displayName = "Random Mission";
    rand.isRandom = true;
    rand.requiredBaseEpisode = 1;
    rand.requiredSubEpisode = 1;
    ContractEntry trophy;
    trophy.objectName = "Trophy1";
    trophy.displayName = "Trophy Mission";
    trophy.isTrophyHunt = true;
    trophy.requiredBaseEpisode = 1;
    trophy.requiredSubEpisode = 1;
    catalog.contracts = {normal, rand, trophy};

    StoreItem cheapWeapon;
    cheapWeapon.kind = StoreItem::Kind::Weapon;
    cheapWeapon.id = "Rifle";
    cheapWeapon.displayName = "Tranq Rifle";
    cheapWeapon.price = 100;
    cheapWeapon.uiRangeBar = 8;
    cheapWeapon.uiStunBar = 5;
    cheapWeapon.uiAmmoBar = 6;
    StoreItem expensiveWeapon;
    expensiveWeapon.kind = StoreItem::Kind::Weapon;
    expensiveWeapon.id = "Cannon";
    expensiveWeapon.displayName = "Dart Cannon";
    expensiveWeapon.price = 500;
    expensiveWeapon.baseEpisode = 1;
    expensiveWeapon.subEpisode = 1;
    catalog.weapons = {cheapWeapon, expensiveWeapon};

    CareerFlow flow;
    HunterProfileState profile;
    profile.name = "Tester";
    profile.credits = 150;
    profile.ownedWeapons.insert("Rifle");
    profile.equippedWeaponId = "Rifle";
    profile.equippedWeaponIds = {"Rifle"};
    pp::require(flow.selectProfile(profile).ok, "rowtip: selectProfile");

    const auto contractVm = buildContractSelectView(flow, catalog, false);
    pp::require(contractVm.findRow("Mission11") != nullptr &&
                    contractVm.findRow("Mission11")->tooltip == kChooseMissionTip,
                "rowtip: normal contract tooltip");
    pp::require(contractVm.findRow("Random1") != nullptr &&
                    contractVm.findRow("Random1")->tooltip == kRandomMissionTip,
                "rowtip: random contract tooltip");
    pp::require(contractVm.findRow("Trophy1") != nullptr &&
                    contractVm.findRow("Trophy1")->tooltip == kTrophyMissionTip,
                "rowtip: trophy contract tooltip");

    // 2. LoadoutStore subtitle stats + kNeedMoreMoneyPrompt row tooltip.
    const auto storeVm = buildLoadoutStoreView(flow, catalog);
    const auto* rifleRow = storeVm.findRow("Rifle");
    pp::require(rifleRow != nullptr &&
                    rifleRow->subtitle == "Weapon (Range: 8 / Stun: 5 / Ammo: 6)",
                "rowtip: Rifle stats subtitle");
    pp::require(rifleRow->tooltip.empty(), "rowtip: owned Rifle has no need-money tooltip");

    const auto* cannonRow = storeVm.findRow("Cannon");
    pp::require(cannonRow != nullptr && cannonRow->locked &&
                    cannonRow->tooltip == kNeedMoreMoneyPrompt,
                "rowtip: unaffordable Cannon gets kNeedMoreMoneyPrompt tooltip");

    // Verify stats remain before " [Missing asset]" suffix.
    StoreAssetReport report;
    StoreAssetCheck check;
    check.itemId = "Rifle";
    check.ssmSource = "missing.ssm";
    check.ssmName = "rifle";
    check.hasReference = true;
    check.sourceFound = false;
    check.nameFound = false;
    report.checks.push_back(check);
    report.referencedItems = 1u;
    const auto diagVm = buildLoadoutStoreView(flow, catalog, &report);
    const auto* diagRifle = diagVm.findRow("Rifle");
    pp::require(diagRifle != nullptr &&
                    diagRifle->subtitle == "Weapon (Range: 8 / Stun: 5 / Ammo: 6) [Missing asset]",
                "rowtip: Rifle stats subtitle precedes missing asset suffix");

    // 3. MenuController::dispatchAction("load_last_hunter") on ProfileSelect.
    ScopedTempDir tmp("load_last_hunter_shortcut");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    pp::profile::SandboxProfileStore store(root);
    MenuController ctrl(store, catalog, nullptr, false);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    pp::require(ctrl.dispatchAction("profiles").ok &&
                    ctrl.currentScreen() == ScreenId::ProfileSelect,
                "load_last_hunter: enter ProfileSelect");
    const auto missingRes = ctrl.dispatchAction("load_last_hunter");
    pp::require(!missingRes.ok && missingRes.error == "no last hunter saved",
                "load_last_hunter: missing fails cleanly");
    pp::require(!trace.empty() &&
                    trace.entries().back().actionId == "load_last_hunter" &&
                    !trace.entries().back().ok,
                "load_last_hunter: missing traced once as failure");

    pp::require(ctrl.createHunter("SavedHunter", true).ok,
                "load_last_hunter: create SavedHunter");
    ctrl.flow().clearProfile();
    pp::require(ctrl.flow().transitionTo(ScreenId::ProfileSelect).ok,
                "load_last_hunter: back to ProfileSelect");
    const auto traceBeforeLoad = trace.size();
    const auto loadRes = ctrl.dispatchAction("load_last_hunter");
    pp::require(loadRes.ok && ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "SavedHunter",
                "load_last_hunter: loads saved last_hunter");
    pp::require(trace.size() == traceBeforeLoad + 1u &&
                    trace.entries().back().actionId == "load_last_hunter" &&
                    trace.entries().back().payload == "SavedHunter" &&
                    trace.entries().back().ok,
                "load_last_hunter: success traced exactly once");
}

void testAssetKeysSettingsTipsAndInspectTrophyShortcut() {
    using namespace pp::ui;

    // 1. loadingTipKey formatting and bounds (0x005F7018 "TipS%03d").
    pp::require(loadingTipKey(-1).empty(), "loadingTipKey: -1 empty");
    pp::require(loadingTipKey(0) == "TipS000", "loadingTipKey: 0");
    pp::require(loadingTipKey(7) == "TipS007", "loadingTipKey: 7");
    pp::require(loadingTipKey(123) == "TipS123", "loadingTipKey: 123");
    pp::require(loadingTipKey(1000).empty(), "loadingTipKey: 1000 empty");

    // 2. Authentic settings toggle tooltip constants (0x005F94BC..0x005F9AD4).
    pp::require(kSet3DSoundOnTip == "Set 3D sound buffers on.", "tip: 3d sound on");
    pp::require(kSet3DSoundOffTip == "Set 3D sound buffers off.", "tip: 3d sound off");
    pp::require(kSetSoundOnTip == "Set sound on.", "tip: sound on");
    pp::require(kSetSoundOffTip == "Set sound off.", "tip: sound off");
    pp::require(kSetMusicOnTip == "Set music on.", "tip: music on");
    pp::require(kSetMusicOffTip == "Set music off.", "tip: music off");
    pp::require(kSetAmbientAnimalsOnTip == "Set ambient animals on.", "tip: ambient on");
    pp::require(kSetAmbientAnimalsOffTip == "Set ambient animals off.", "tip: ambient off");

    // 3. MainMenu backgroundAssetKey uses mainMenuUpsellAssetKey(unlockedEpisode.baseEpisode).
    CareerFlow flow;
    pp::require(buildMainMenuView(flow).backgroundAssetKey.empty(),
                "mainmenu: no profile has empty upsell backgroundAssetKey");
    HunterProfileState profile;
    profile.name = "UpsellHunter";
    profile.unlockedEpisode.baseEpisode = 3;
    profile.unlockedEpisode.subEpisode = 1;
    TrophyRecord rec;
    rec.species = "Utahraptor";
    rec.sex = "male";
    rec.weight = 1200;
    rec.missionName = "Mission11";
    profile.trophies.push_back(rec);
    pp::require(flow.selectProfile(profile).ok, "upsell: selectProfile");
    pp::require(buildMainMenuView(flow).backgroundAssetKey == "main_menu:pp_upsell_for_e3",
                "mainmenu: active ep3 profile gets pp_upsell_for_e3");

    // 4. ContractSelect row.starAssetKey reflects selection/completion state.
    CareerCatalog catalog;
    ContractEntry m1;
    m1.objectName = "Mission11";
    m1.displayName = "M1";
    m1.requiredBaseEpisode = 1;
    m1.requiredSubEpisode = 1;
    ContractEntry m2;
    m2.objectName = "Mission12";
    m2.displayName = "M2";
    m2.requiredBaseEpisode = 1;
    m2.requiredSubEpisode = 2;
    catalog.contracts = {m1, m2};
    flow.activeProfile()->completedMissions.insert("Mission11");
    pp::require(flow.selectContract(catalog, "Mission12", false).ok, "star: select Mission12");
    const auto contractVm = buildContractSelectView(flow, catalog, false);
    pp::require(contractVm.findRow("Mission11") != nullptr &&
                    contractVm.findRow("Mission11")->starAssetKey ==
                        "choose_mission:small_star_hi",
                "star: completed unselected row uses small_star_hi");
    pp::require(contractVm.findRow("Mission12") != nullptr &&
                    contractVm.findRow("Mission12")->starAssetKey ==
                        "choose_mission:big_star_hi",
                "star: selected row uses big_star_hi");
    flow.activeProfile()->completedMissions.clear();
    pp::require(flow.selectContract(catalog, "Mission12", false).ok, "star: re-select Mission12");
    const auto contractVm2 = buildContractSelectView(flow, catalog, false);
    pp::require(contractVm2.findRow("Mission11") != nullptr &&
                    contractVm2.findRow("Mission11")->starAssetKey ==
                        "choose_mission:small_star_lo",
                "star: incomplete unselected row uses small_star_lo");

    // 5. MenuController::dispatchAction("inspect_trophy") on TrophyRoom.
    ScopedTempDir tmp("inspect_trophy_shortcut");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    pp::profile::SandboxProfileStore store(root);
    MenuController ctrl(store, catalog, nullptr, false);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);
    pp::require(ctrl.flow().selectProfile(profile).ok, "inspect_trophy: selectProfile");
    pp::require(ctrl.flow().transitionTo(ScreenId::TrophyRoom).ok,
                "inspect_trophy: enter TrophyRoom");
    const auto emptyRes = ctrl.dispatchAction("inspect_trophy", "   ");
    pp::require(!emptyRes.ok && emptyRes.error == "trophy actor name must not be empty" &&
                    trace.entries().back().payload.empty(),
                "inspect_trophy: whitespace rejected with empty trace payload");
    const auto missRes = ctrl.dispatchAction("inspect_trophy", "  Trophy-999  ");
    pp::require(!missRes.ok && missRes.error == "trophy actor not found: Trophy-999" &&
                    trace.entries().back().payload == "Trophy-999",
                "inspect_trophy: missing actor fails cleanly with trimmed trace payload");

    const auto gallery = TrophyRoomGallery::build(ctrl.flow().activeProfile()->trophies);
    pp::require(!gallery.signs().empty(), "inspect_trophy: gallery has sign");
    const std::string actorName = gallery.signs().front().actorName;
    std::string lowerActor = actorName;
    for (char& ch : lowerActor) {
        if (ch >= 'A' && ch <= 'Z') {
            ch = static_cast<char>(ch - 'A' + 'a');
        }
    }
    const auto traceBeforeOk = trace.size();
    const auto okRes = ctrl.dispatchAction("inspect_trophy", "  " + lowerActor + "  ");
    pp::require(okRes.ok && ctrl.lastStatusMessage().find("Utahraptor") != std::string::npos,
                "inspect_trophy: valid actor succeeds with title in status");
    pp::require(trace.size() == traceBeforeOk + 1u &&
                    trace.entries().back().actionId == "inspect_trophy" &&
                    trace.entries().back().payload == actorName &&
                    trace.entries().back().ok,
                "inspect_trophy: valid actor traced canonically once");

    const auto filterTraceBefore = trace.size();
    pp::require(ctrl.dispatchAction("filter_species", "  Utahraptor  ").ok &&
                    ctrl.trophySpeciesFilter() == "Utahraptor" &&
                    trace.size() == filterTraceBefore + 1u &&
                    trace.entries().back().payload == "Utahraptor",
                "filter_species: trimmed payload traced");
    pp::require(ctrl.dispatchAction("filter_species", "  \t ").ok &&
                    ctrl.trophySpeciesFilter().empty() &&
                    trace.entries().back().payload.empty(),
                "filter_species: whitespace-only payload traced empty");
}

void testControlLabelsMissionLabelAndInspectSpeciesShortcut() {
    using namespace pp::ui;

    // 1. formatMissionLabel (0x005F91F8 "Mission %d").
    pp::require(formatMissionLabel(-1).empty(), "formatMissionLabel: negative returns empty");
    pp::require(formatMissionLabel(1) == "Mission 1", "formatMissionLabel: 1");
    pp::require(formatMissionLabel(12) == "Mission 12", "formatMissionLabel: 12");

    // 2. Authentic control/keybind display labels (0x005FA0A8 - 0x005FA18C).
    pp::require(kControlFireWeaponLabel == "Fire Weapon", "control Fire Weapon");
    pp::require(kControlReloadWeaponLabel == "Reload Weapon", "control Reload Weapon");
    pp::require(kControlNextWeaponLabel == "Next Weapon", "control Next Weapon");
    pp::require(kControlChangeWeaponModeLabel == "Change Weapon Mode",
                "control Change Weapon Mode");
    pp::require(kControlCollectDinoLabel == "Collect Dinosaur", "control Collect Dinosaur");
    pp::require(kControlWalkForwardLabel == "Walk Forward", "control Walk Forward");
    pp::require(kControlWalkBackwardsLabel == "Walk Backwards", "control Walk Backwards");
    pp::require(kControlWalkLeftLabel == "Walk Left", "control Walk Left");
    pp::require(kControlWalkRightLabel == "Walk Right", "control Walk Right");
    pp::require(kControlCrouchLabel == "Crouch", "control Crouch");
    pp::require(kControlStasisMineLabel == "Stasis Mine", "control Stasis Mine");
    pp::require(kControlBinocularsLabel == "Binoculars", "control Binoculars");
    pp::require(kControlThermalOpticsLabel == "Thermal Optics", "control Thermal Optics");
    pp::require(kControlDinoBaitLabel == "Dino Bait", "control Dino Bait");
    pp::require(kControlMissionRecapLabel == "Mission Re-Cap", "control Mission Re-Cap");

    // 3. MenuController::inspectDinopediaSpecies and dispatchAction("inspect_species").
    ScopedTempDir tmp("inspect_species_shortcut");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    pp::profile::SandboxProfileStore store(root);
    CareerCatalog catalog;

    // Null DinopediaCatalog path.
    {
        MenuController ctrl(store, catalog, nullptr, false);
        pp::require(ctrl.inspectDinopediaSpecies("TRex") == nullptr,
                    "inspectDinopediaSpecies: null catalog returns nullptr");
        pp::require(ctrl.flow().transitionTo(ScreenId::Dinopedia).ok,
                    "inspect_species(null): enter Dinopedia");
        const auto emptyRes = ctrl.dispatchAction("inspect_species", "   ");
        pp::require(!emptyRes.ok && emptyRes.error == "species name must not be empty",
                    "inspect_species(null): whitespace rejected");
        const auto noCatRes = ctrl.dispatchAction("inspect_species", "TRex");
        pp::require(!noCatRes.ok && noCatRes.error == "dinopedia catalog not available",
                    "inspect_species(null): missing catalog fails cleanly");
    }

    // Populated DinopediaCatalog path.
    const std::string sss =
        "object Carnivore {\n"
        "}\n"
        "object Utahraptor:Carnivore {\n"
        "    set description \"Fast pack predator.\"\n"
        "}\n";
    const DinopediaCatalog dinoCat = DinopediaCatalog::buildFromSss(sss);
    MenuController ctrl(store, catalog, &dinoCat, false);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);
    pp::require(ctrl.inspectDinopediaSpecies("   ") == nullptr,
                "inspectDinopediaSpecies: whitespace returns nullptr");
    pp::require(ctrl.inspectDinopediaSpecies("utahraptor") != nullptr,
                "inspectDinopediaSpecies: case-insensitive lookup succeeds");
    pp::require(ctrl.flow().transitionTo(ScreenId::Dinopedia).ok,
                "inspect_species: enter Dinopedia");

    const auto missRes = ctrl.dispatchAction("inspect_species", "  Triceratops  ");
    pp::require(!missRes.ok && missRes.error == "species not found: Triceratops" &&
                    trace.entries().back().payload == "Triceratops",
                "inspect_species: missing species fails cleanly with trimmed trace payload");

    const auto traceBeforeOk = trace.size();
    const auto okRes = ctrl.dispatchAction("inspect_species", "  utahraptor  ");
    pp::require(okRes.ok && ctrl.lastStatusMessage() == "Inspected species: Utahraptor",
                "inspect_species: valid species succeeds with canonical name in status");
    pp::require(trace.size() == traceBeforeOk + 1u &&
                    trace.entries().back().actionId == "inspect_species" &&
                    trace.entries().back().payload == "Utahraptor" &&
                    trace.entries().back().ok,
                "inspect_species: valid species traced canonically once");
}

void testLoaderBackgroundKeysAndControlBindingCommands() {
    using namespace pp::ui;

    // Trophy hunt always overrides time-of-day backdrop.
    pp::require(loaderBackgroundAssetKey("day", true) == "loader:load_trophy",
                "loader key: trophy hunt overrides day");
    pp::require(loaderBackgroundAssetKey("night", true) == "loader:load_trophy",
                "loader key: trophy hunt overrides night");
    pp::require(loaderBackgroundAssetKey("", true) == "loader:load_trophy",
                "loader key: trophy hunt overrides empty");

    // Named time-of-day strings (case-insensitive + trimmed).
    pp::require(loaderBackgroundAssetKey("", false) == "loader:load_day",
                "loader key: empty defaults to day");
    pp::require(loaderBackgroundAssetKey("   \t  ", false) == "loader:load_day",
                "loader key: whitespace defaults to day");
    pp::require(loaderBackgroundAssetKey("day", false) == "loader:load_day",
                "loader key: day");
    pp::require(loaderBackgroundAssetKey(" DAY ", false) == "loader:load_day",
                "loader key: uppercase trimmed DAY");
    pp::require(loaderBackgroundAssetKey("dawn", false) == "loader:load_dawn",
                "loader key: dawn");
    pp::require(loaderBackgroundAssetKey("Dusk", false) == "loader:load_dawn",
                "loader key: dusk maps to dawn");
    pp::require(loaderBackgroundAssetKey("NIGHT", false) == "loader:load_night",
                "loader key: night");

    // HH:MM time-of-day ranges from CareerCatalog.
    pp::require(loaderBackgroundAssetKey("00:00", false) == "loader:load_night",
                "loader key: 00:00 is night");
    pp::require(loaderBackgroundAssetKey("04:59", false) == "loader:load_night",
                "loader key: 04:59 is night");
    pp::require(loaderBackgroundAssetKey("05:00", false) == "loader:load_dawn",
                "loader key: 05:00 is dawn");
    pp::require(loaderBackgroundAssetKey("7:59", false) == "loader:load_dawn",
                "loader key: 7:59 is dawn");
    pp::require(loaderBackgroundAssetKey("08:00", false) == "loader:load_day",
                "loader key: 08:00 is day");
    pp::require(loaderBackgroundAssetKey("17:59", false) == "loader:load_day",
                "loader key: 17:59 is day");
    pp::require(loaderBackgroundAssetKey("18:00", false) == "loader:load_dawn",
                "loader key: 18:00 is dawn");
    pp::require(loaderBackgroundAssetKey("19:59", false) == "loader:load_dawn",
                "loader key: 19:59 is dawn");
    pp::require(loaderBackgroundAssetKey("20:00", false) == "loader:load_night",
                "loader key: 20:00 is night");
    pp::require(loaderBackgroundAssetKey("23:59", false) == "loader:load_night",
                "loader key: 23:59 is night");

    // Invalid time-of-day strings return empty.
    pp::require(loaderBackgroundAssetKey("24:00", false).empty(),
                "loader key: invalid hour 24:00");
    pp::require(loaderBackgroundAssetKey("12:60", false).empty(),
                "loader key: invalid minute 12:60");
    pp::require(loaderBackgroundAssetKey("noonish", false).empty(),
                "loader key: unknown string");

    // Authentic control/keybind console commands (0x005FA1B0-0x005FA274).
    pp::require(kControlReloadCmd == "reload" &&
                    kControlCrouchCmd == "crouch" &&
                    kControlCollectDinoCmd == "set weapon TSU" &&
                    kControlCallboxCmd == "set weapon callbox" &&
                    kControlStasisMineCmd == "set weapon StasisMine" &&
                    kControlBinocularsCmd == "usebinoculars" &&
                    kControlNightVisionCmd == "usenightvision" &&
                    kControlThermalOpticsCmd == "usethermal" &&
                    kControlDinoBaitCmd == "set weapon bait" &&
                    kControlMissionRecapCmd == "showmission",
                "control cmds: exact authentic command strings");

    pp::require(kDefaultControlBindings.size() == 10u,
                "control bindings: expected 9 paired entries");
    pp::require(findControlCommand(kControlReloadWeaponLabel) == "reload",
                "control bindings: Reload Weapon -> reload");
    pp::require(findControlCommand(kControlCollectDinoLabel) == "set weapon TSU",
                "control bindings: Collect Dinosaur -> set weapon TSU");
    pp::require(findControlCommand(kControlThermalOpticsLabel) == "usethermal",
                "control bindings: Thermal Optics -> usethermal");
    pp::require(findControlCommand(kControlMissionRecapLabel) == "showmission",
                "control bindings: Mission Re-Cap -> showmission");
    pp::require(findControlCommand("NonExistent").empty(),
                "control bindings: missing label returns empty");
}

void testControlsViewAndMenuConfigCvars() {
    using namespace pp::ui;
    using namespace pp::profile;

    // 1) buildControlsView() exposes all default control bindings.
    const ScreenViewModel vm = buildControlsView();
    pp::require(vm.screenId == ScreenId::MainMenu,
                "controls view: screenId should be MainMenu");
    pp::require(vm.screenKey == "controls",
                "controls view: screenKey should be controls");
    pp::require(vm.title == "Controls",
                "controls view: title should be Controls");
    pp::require(!vm.summaryLines.empty() && vm.summaryLines[0] == "Bindings: 10",
                "controls view: summaryLines should report 9 bindings");
    pp::require(vm.rows.size() == kDefaultControlBindings.size(),
                "controls view: row count should match kDefaultControlBindings");
    const ScreenRow* reloadRow = vm.findRow("reload");
    pp::require(reloadRow != nullptr && reloadRow->title == kControlReloadWeaponLabel &&
                    reloadRow->value == "reload",
                "controls view: reload row mismatch");
    const ScreenRow* collectRow = vm.findRow("set weapon TSU");
    pp::require(collectRow != nullptr && collectRow->title == kControlCollectDinoLabel &&
                    collectRow->value == "set weapon TSU",
                "controls view: collect dino row mismatch");
    const ScreenAction* backAction = vm.findAction("back");
    pp::require(backAction != nullptr && backAction->enabled &&
                    backAction->targetScreen == ScreenId::MainMenu &&
                    backAction->tooltip == kReturnToMainMenuTip,
                "controls view: back action mismatch");

    // 2) GameConfig interfacemusic / quickexitmenu round-trip via SandboxProfileStore.
    ScopedTempDir tmp("controls_cfg");
    SandboxProfileStore store(SandboxRoot::fromPath(tmp.dir));
    GameConfig cfg = store.loadConfig();
    pp::require(!cfg.interfaceMusicEnabled().has_value(),
                "game config: interfacemusic defaults to unset");
    pp::require(!cfg.quickExitMenuEnabled().has_value(),
                "game config: quickexitmenu defaults to unset");

    cfg.setInterfaceMusicEnabled(true);
    cfg.setQuickExitMenuEnabled(true);
    store.saveConfig(cfg);

    GameConfig loaded = store.loadConfig();
    pp::require(loaded.interfaceMusicEnabled() == 1,
                "game config: interfacemusic round-trips 1");
    pp::require(loaded.quickExitMenuEnabled() == 1,
                "game config: quickexitmenu round-trips 1");

    loaded.setInterfaceMusicEnabled(false);
    loaded.setQuickExitMenuEnabled(false);
    store.saveConfig(loaded);

    const GameConfig loadedOff = store.loadConfig();
    pp::require(loadedOff.interfaceMusicEnabled() == 0,
                "game config: interfacemusic round-trips 0");
    pp::require(loadedOff.quickExitMenuEnabled() == 0,
                "game config: quickexitmenu round-trips 0");

    // Verify SettingsSnapshot + adapter + buildSettingsView round-trip both cvars.
    SettingsSnapshot snapOff = toSettingsSnapshot(loadedOff);
    pp::require(!snapOff.interfaceMusicEnabled && !snapOff.quickExitMenuEnabled,
                "settings snapshot: reads interfacemusic=0 and quickexitmenu=0");
    const auto vmOff = buildSettingsView(snapOff);
    const auto* musicOffRow = vmOff.findRow("interfacemusic");
    const auto* quickOffRow = vmOff.findRow("quickexitmenu");
    pp::require(musicOffRow != nullptr && musicOffRow->value == "Off" &&
                    musicOffRow->tooltip == kSetMusicOffTip,
                "settings view: interfacemusic Off row and tooltip");
    pp::require(quickOffRow != nullptr && quickOffRow->value == "Off",
                "settings view: quickexitmenu Off row");

    SettingsSnapshot snapOn = snapOff;
    snapOn.interfaceMusicEnabled = true;
    snapOn.quickExitMenuEnabled = true;
    GameConfig cfgOn;
    applySettingsSnapshot(cfgOn, snapOn);
    pp::require(cfgOn.interfaceMusicEnabled() == 1 && cfgOn.quickExitMenuEnabled() == 1,
                "settings snapshot: applySettingsSnapshot writes interfacemusic and quickexitmenu");
    const auto vmOn = buildSettingsView(toSettingsSnapshot(cfgOn));
    const auto* musicOnRow = vmOn.findRow("interfacemusic");
    const auto* quickOnRow = vmOn.findRow("quickexitmenu");
    pp::require(musicOnRow != nullptr && musicOnRow->value == "On" &&
                    musicOnRow->tooltip == kSetMusicOnTip,
                "settings view: interfacemusic On row and tooltip");
    pp::require(quickOnRow != nullptr && quickOnRow->value == "On",
                "settings view: quickexitmenu On row");

    // 3) GameConfig snd_3denabled / snd_music / ambient_animals / gfx_fastscopes round-trip.
    GameConfig avCfg;
    pp::require(!avCfg.sound3DEnabled().has_value() && !avCfg.soundMusicEnabled().has_value() &&
                    !avCfg.ambientAnimalsEnabled().has_value() && !avCfg.fastScopesEnabled().has_value(),
                "game config: audio/ambient/scope cvars default to unset");
    avCfg.setSound3DEnabled(false);
    avCfg.setSoundMusicEnabled(false);
    avCfg.setAmbientAnimalsEnabled(false);
    avCfg.setFastScopesEnabled(true);
    store.saveConfig(avCfg);
    const GameConfig avLoaded = store.loadConfig();
    pp::require(avLoaded.sound3DEnabled() == 0 && avLoaded.soundMusicEnabled() == 0 &&
                    avLoaded.ambientAnimalsEnabled() == 0 && avLoaded.fastScopesEnabled() == 1,
                "game config: snd_3denabled/snd_music/ambient_animals/gfx_fastscopes round-trip");

    SettingsSnapshot avSnap = toSettingsSnapshot(avLoaded);
    pp::require(!avSnap.sound3DEnabled && !avSnap.soundMusicEnabled &&
                    !avSnap.ambientAnimalsEnabled && avSnap.fastScopesEnabled,
                "settings snapshot: reads audio/ambient/scope cvars");
    const auto avVmOff = buildSettingsView(avSnap);
    pp::require(avVmOff.findRow("snd_3denabled")->value == "Off" &&
                    avVmOff.findRow("snd_3denabled")->tooltip == kSet3DSoundOffTip &&
                    avVmOff.findRow("snd_music")->value == "Off" &&
                    avVmOff.findRow("snd_music")->tooltip == kSetMusicOffTip &&
                    avVmOff.findRow("ambient_animals")->value == "Off" &&
                    avVmOff.findRow("ambient_animals")->tooltip == kSetAmbientAnimalsOffTip &&
                    avVmOff.findRow("gfx_fastscopes")->value == "On",
                "settings view: off tooltips and fast scopes On");

    avSnap.sound3DEnabled = true;
    avSnap.soundMusicEnabled = true;
    avSnap.ambientAnimalsEnabled = true;
    avSnap.fastScopesEnabled = false;
    GameConfig avCfgOn;
    applySettingsSnapshot(avCfgOn, avSnap);
    pp::require(avCfgOn.sound3DEnabled() == 1 && avCfgOn.soundMusicEnabled() == 1 &&
                    avCfgOn.ambientAnimalsEnabled() == 1 && avCfgOn.fastScopesEnabled() == 0,
                "settings snapshot: applySettingsSnapshot writes audio/ambient/scope cvars");
    const auto avVmOn = buildSettingsView(toSettingsSnapshot(avCfgOn));
    pp::require(avVmOn.findRow("snd_3denabled")->value == "On" &&
                    avVmOn.findRow("snd_3denabled")->tooltip == kSet3DSoundOnTip &&
                    avVmOn.findRow("snd_music")->value == "On" &&
                    avVmOn.findRow("snd_music")->tooltip == kSetMusicOnTip &&
                    avVmOn.findRow("ambient_animals")->value == "On" &&
                    avVmOn.findRow("ambient_animals")->tooltip == kSetAmbientAnimalsOnTip &&
                    avVmOn.findRow("gfx_fastscopes")->value == "Off",
                "settings view: on tooltips and fast scopes Off");

    // 4) GameConfig snd_3dresolution / snd_3dsoftware / inp_aiming_nload / inp_slope round-trip.
    GameConfig extCfg;
    pp::require(!extCfg.sound3DResolution().has_value() && !extCfg.sound3DSoftware().has_value() &&
                    !extCfg.inputAimingNoLoad().has_value() && !extCfg.inputSlopeEnabled().has_value(),
                "game config: extended audio/input cvars default to unset");
    extCfg.setSound3DResolution(2);
    extCfg.setSound3DSoftware(true);
    extCfg.setInputAimingNoLoad(true);
    extCfg.setInputSlopeEnabled(false);
    store.saveConfig(extCfg);
    const GameConfig extLoaded = store.loadConfig();
    pp::require(extLoaded.sound3DResolution() == 2 && extLoaded.sound3DSoftware() == 1 &&
                    extLoaded.inputAimingNoLoad() == 1 && extLoaded.inputSlopeEnabled() == 0,
                "game config: snd_3dresolution/snd_3dsoftware/inp_aiming_nload/inp_slope round-trip");

    SettingsSnapshot extSnap = toSettingsSnapshot(extLoaded);
    pp::require(extSnap.sound3DResolution == 2 && extSnap.sound3DSoftware &&
                    extSnap.inputAimingNoLoad && !extSnap.inputSlopeEnabled,
                "settings snapshot: reads extended audio/input cvars");
    const auto extVm = buildSettingsView(extSnap);
    pp::require(extVm.findRow("snd_3dresolution")->value == "2" &&
                    extVm.findRow("snd_3dsoftware")->value == "On" &&
                    extVm.findRow("inp_aiming_nload")->value == "On" &&
                    extVm.findRow("inp_slope")->value == "Off",
                "settings view: extended audio/input cvars rendered");

    extSnap.sound3DResolution = 1;
    extSnap.sound3DSoftware = false;
    extSnap.inputAimingNoLoad = false;
    extSnap.inputSlopeEnabled = true;
    GameConfig extCfgDefaulted;
    applySettingsSnapshot(extCfgDefaulted, extSnap);
    pp::require(extCfgDefaulted.sound3DResolution() == 1 && extCfgDefaulted.sound3DSoftware() == 0 &&
                    extCfgDefaulted.inputAimingNoLoad() == 0 && extCfgDefaulted.inputSlopeEnabled() == 1,
                "settings snapshot: applySettingsSnapshot writes extended audio/input cvars");
    const auto extVm2 = buildSettingsView(toSettingsSnapshot(extCfgDefaulted));
    pp::require(extVm2.findRow("snd_3dresolution")->value == "1" &&
                    extVm2.findRow("snd_3dsoftware")->value == "Off" &&
                    extVm2.findRow("inp_aiming_nload")->value == "Off" &&
                    extVm2.findRow("inp_slope")->value == "On",
                "settings view: extended audio/input cvars updated");

    // 5) GameConfig cl_lgunimage / cfg_sysprofile / game_projectiles round-trip.
    GameConfig miscCfg;
    pp::require(!miscCfg.leftGunImage().has_value() && !miscCfg.systemProfile().has_value() &&
                    !miscCfg.gameProjectilesEnabled().has_value(),
                "game config: cl_lgunimage/cfg_sysprofile/game_projectiles default to unset");
    miscCfg.setLeftGunImage(true);
    miscCfg.setSystemProfile(3);
    miscCfg.setGameProjectilesEnabled(false);
    store.saveConfig(miscCfg);
    const GameConfig miscLoaded = store.loadConfig();
    pp::require(miscLoaded.leftGunImage() == 1 && miscLoaded.systemProfile() == 3 &&
                    miscLoaded.gameProjectilesEnabled() == 0,
                "game config: cl_lgunimage/cfg_sysprofile/game_projectiles round-trip");

    SettingsSnapshot miscSnap = toSettingsSnapshot(miscLoaded);
    pp::require(miscSnap.leftGunImage && miscSnap.systemProfile == 3 &&
                    !miscSnap.gameProjectilesEnabled,
                "settings snapshot: reads cl_lgunimage/cfg_sysprofile/game_projectiles");
    const auto miscVm = buildSettingsView(miscSnap);
    pp::require(miscVm.findRow("cl_lgunimage")->value == "On" &&
                    miscVm.findRow("cfg_sysprofile")->value == "3" &&
                    miscVm.findRow("game_projectiles")->value == "Off",
                "settings view: cl_lgunimage/cfg_sysprofile/game_projectiles rendered");

    miscSnap.leftGunImage = false;
    miscSnap.systemProfile = 1;
    miscSnap.gameProjectilesEnabled = true;
    GameConfig miscCfgUpdated;
    applySettingsSnapshot(miscCfgUpdated, miscSnap);
    pp::require(miscCfgUpdated.leftGunImage() == 0 && miscCfgUpdated.systemProfile() == 1 &&
                    miscCfgUpdated.gameProjectilesEnabled() == 1,
                "settings snapshot: applySettingsSnapshot writes cl_lgunimage/cfg_sysprofile/game_projectiles");
    const auto miscVm2 = buildSettingsView(toSettingsSnapshot(miscCfgUpdated));
    pp::require(miscVm2.findRow("cl_lgunimage")->value == "Off" &&
                    miscVm2.findRow("cfg_sysprofile")->value == "1" &&
                    miscVm2.findRow("game_projectiles")->value == "On",
                "settings view: cl_lgunimage/cfg_sysprofile/game_projectiles updated");
}

void testMenuControllerControlsAndSettingsHelpers() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("ctrl_settings_helpers");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog cat;
    MenuController ctrl(store, cat);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    // 1) buildControlsViewModel matches buildControlsView().
    const auto controlsVm = ctrl.buildControlsViewModel();
    pp::require(controlsVm.screenKey == "controls" && controlsVm.title == "Controls",
                "buildControlsViewModel returns Controls screen view model");
    pp::require(controlsVm.rows.size() == kDefaultControlBindings.size(),
                "buildControlsViewModel contains all default control bindings");
    pp::require(controlsVm.findRow("reload") != nullptr &&
                    controlsVm.findRow("reload")->title == kControlReloadWeaponLabel,
                "buildControlsViewModel includes authentic reload binding");

    // 2) Seed config.cfg with last_hunter / last_mission and toggle boolean cvars.
    SettingsSnapshot initial;
    initial.lastHunter = "ToggleHunter";
    initial.lastMission = "Mission11";
    initial.hudEnabled = true;
    initial.leftGunImage = false;
    initial.gameProjectilesEnabled = true;
    initial.fov = 75;
    ctrl.saveSettings(initial);

    pp::require(ctrl.toggleSetting("cl_hud").ok, "toggle cl_hud succeeds");
    pp::require(ctrl.toggleSetting("cl_lgunimage").ok, "toggle cl_lgunimage succeeds");
    pp::require(ctrl.toggleSetting("game_projectiles").ok, "toggle game_projectiles succeeds");

    const SettingsSnapshot afterToggle = ctrl.loadSettings();
    pp::require(!afterToggle.hudEnabled && afterToggle.leftGunImage &&
                    !afterToggle.gameProjectilesEnabled,
                "toggleSetting flips and persists boolean cvars");
    pp::require(afterToggle.lastHunter == "ToggleHunter" &&
                    afterToggle.lastMission == "Mission11" &&
                    afterToggle.fov == 75,
                "toggleSetting preserves unrelated config cvars");

    // 3) Error paths: empty key, non-boolean integer cvar, unknown key.
    pp::require(!ctrl.toggleSetting("").ok, "toggleSetting rejects empty key");
    pp::require(!ctrl.toggleSetting("   ").ok, "toggleSetting rejects whitespace key");
    pp::require(!ctrl.toggleSetting("cl_fov").ok, "toggleSetting rejects non-boolean cvar");
    pp::require(!ctrl.toggleSetting("does_not_exist").ok, "toggleSetting rejects unknown key");
    pp::require(trace.failureCount() == 4u, "toggleSetting records failed traces");

    // 4) resetSettingsToDefaults(true) preserves last_hunter & last_mission.
    pp::require(ctrl.resetSettingsToDefaults(true).ok,
                "resetSettingsToDefaults(true) succeeds");
    const SettingsSnapshot kept = ctrl.loadSettings();
    pp::require(kept.hudEnabled && !kept.leftGunImage && kept.gameProjectilesEnabled &&
                    kept.fov == 90,
                "resetSettingsToDefaults(true) restores default settings");
    pp::require(kept.lastHunter == "ToggleHunter" && kept.lastMission == "Mission11",
                "resetSettingsToDefaults(true) preserves last_hunter and last_mission");

    // 5) resetSettingsToDefaults(false) clears last_hunter & last_mission as well.
    pp::require(ctrl.resetSettingsToDefaults(false).ok,
                "resetSettingsToDefaults(false) succeeds");
    const SettingsSnapshot cleared = ctrl.loadSettings();
    pp::require(cleared.lastHunter.empty() && cleared.lastMission.empty() &&
                    cleared.hudEnabled && cleared.fov == 90,
                "resetSettingsToDefaults(false) clears last_hunter and last_mission");
}

void testMenuControllerSetSettingIntAndSettingsDispatch() {
    using namespace pp::ui;
    using namespace pp::profile;

    ScopedTempDir tmp("set_int_dispatch");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    // Seed last_hunter & last_mission plus a custom cvar to confirm preservation.
    {
        GameConfig cfg;
        cfg.setLastHunter("IntHunter");
        cfg.setLastMission("Mission12");
        upsertSetRecord(cfg.script, "custom_keep", "preserve_me", true);
        store.saveConfig(cfg);
    }

    // 1) All 5 integer cvars persist via setSettingInt.
    pp::require(ctrl.setSettingInt("cl_huddepth", 2).ok, "setSettingInt cl_huddepth");
    pp::require(ctrl.setSettingInt("cl_scopeindex", 3).ok, "setSettingInt cl_scopeindex");
    pp::require(ctrl.setSettingInt("cl_fov", 105).ok, "setSettingInt cl_fov");
    pp::require(ctrl.setSettingInt("snd_3dresolution", 1).ok, "setSettingInt snd_3dresolution");
    pp::require(ctrl.setSettingInt("cfg_sysprofile", 4).ok, "setSettingInt cfg_sysprofile");

    const SettingsSnapshot afterSet = ctrl.loadSettings();
    pp::require(afterSet.hudDepth == 2 && afterSet.scopeIndex == 3 && afterSet.fov == 105 &&
                    afterSet.sound3DResolution == 1 && afterSet.systemProfile == 4,
                "setSettingInt persists all 5 integer cvars");
    pp::require(afterSet.lastHunter == "IntHunter" && afterSet.lastMission == "Mission12",
                "setSettingInt preserves last_hunter and last_mission");
    pp::require(getLastSetValue(store.loadConfig().script, "custom_keep") == "preserve_me",
                "setSettingInt preserves unrelated cvars");

    // 2) setSettingInt error paths.
    pp::require(!ctrl.setSettingInt("", 1).ok, "empty key rejected");
    pp::require(!ctrl.setSettingInt("   ", 1).ok, "whitespace key rejected");
    pp::require(!ctrl.setSettingInt("cl_hud", 1).ok, "boolean key rejected");
    pp::require(!ctrl.setSettingInt("does_not_exist", 1).ok, "unknown key rejected");

    // 3) dispatchAction shortcuts on MainMenu.
    pp::require(ctrl.currentScreen() == ScreenId::MainMenu, "starts on MainMenu");
    pp::require(ctrl.dispatchAction("toggle_setting", "cl_hud").ok,
                "dispatchAction toggle_setting succeeds");
    pp::require(!ctrl.loadSettings().hudEnabled, "dispatchAction toggled cl_hud off");

    pp::require(ctrl.dispatchAction("set_setting_int", "cl_fov=75").ok,
                "dispatchAction set_setting_int succeeds");
    pp::require(ctrl.loadSettings().fov == 75, "dispatchAction set cl_fov to 75");

    // Negative integer support.
    pp::require(ctrl.dispatchAction("set_setting_int", "cl_huddepth=-1").ok,
                "dispatchAction set_setting_int supports negative int");
    pp::require(ctrl.loadSettings().hudDepth == -1, "dispatchAction set cl_huddepth to -1");

    // 4) dispatchAction malformed payload / error paths.
    pp::require(!ctrl.dispatchAction("set_setting_int", "cl_fov").ok, "missing '=' rejected");
    pp::require(!ctrl.dispatchAction("set_setting_int", "=75").ok, "empty key rejected");
    pp::require(!ctrl.dispatchAction("set_setting_int", "   =75").ok, "whitespace key rejected");
    pp::require(!ctrl.dispatchAction("set_setting_int", "cl_fov=").ok, "empty value rejected");
    pp::require(!ctrl.dispatchAction("set_setting_int", "cl_fov=abc").ok, "non-numeric rejected");
    pp::require(!ctrl.dispatchAction("set_setting_int", "cl_fov=75x").ok, "trailing junk rejected");
    pp::require(!ctrl.dispatchAction("set_setting_int", "cl_fov=999999999999").ok,
                "overflow int rejected");
    pp::require(!ctrl.dispatchAction("set_setting_int", "cl_hud=1").ok,
                "dispatchAction rejects boolean key for set_setting_int");
    pp::require(!ctrl.dispatchAction("reset_settings", "bogus").ok,
                "invalid reset_settings mode rejected");

    // 5) reset_settings via dispatchAction (keep_refs default & clear_refs).
    pp::require(ctrl.dispatchAction("reset_settings").ok,
                "dispatchAction reset_settings (default keep_refs) succeeds");
    const SettingsSnapshot kept = ctrl.loadSettings();
    pp::require(kept.hudEnabled && kept.fov == 90 && kept.lastHunter == "IntHunter" &&
                    kept.lastMission == "Mission12",
                "reset_settings default keeps hunter/mission");

    pp::require(ctrl.dispatchAction("reset_settings", "clear_refs").ok,
                "dispatchAction reset_settings clear_refs succeeds");
    const SettingsSnapshot cleared = ctrl.loadSettings();
    pp::require(cleared.lastHunter.empty() && cleared.lastMission.empty() &&
                    cleared.hudEnabled && cleared.fov == 90,
                "reset_settings clear_refs clears hunter/mission");

    pp::require(trace.entries().size() >= 15u, "trace recorded settings calls");
    pp::require(trace.failureCount() == 13u, "trace recorded all 13 failed settings calls");
}

void testSandboxBindHelpersAndControllerBindings() {
    using pp::SaveScript;
    using pp::profile::GameConfig;
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::MenuController;
    using pp::ui::ScreenFlowTrace;

    // Script-level bind helpers & validation.
    SaveScript script;
    pp::require(pp::profile::listBindRecords(script).empty(), "empty script has no binds");
    pp::require(!pp::profile::getLastBindRecord(script, "r").has_value(),
                "missing bind returns nullopt");
    pp::require(!pp::profile::removeBindRecord(script, "r"),
                "removing missing bind returns false");

    pp::profile::upsertBindRecord(script, "r", "reload", "");
    pp::profile::upsertBindRecord(script, "c", "crouch", "");
    pp::profile::upsertBindRecord(script, "r", "reload", "showmission");
    pp::require(pp::profile::findBindRecords(script, "r").size() == 1u,
                "upsert updates existing bind in place");
    const auto rBind = pp::profile::getLastBindRecord(script, "r");
    pp::require(rBind.has_value() && rBind->primaryCommand == "reload" &&
                    rBind->secondaryCommand == "showmission",
                "updated bind round-trips primary and secondary commands");
    const auto all = pp::profile::listBindRecords(script);
    pp::require(all.size() == 2u && all[0].key == "r" && all[1].key == "c",
                "listBindRecords preserves order");

    // Duplicate bind entries: last-wins for getLastBindRecord & listBindRecords.
    const std::string dupText =
        "bind r \"old_cmd\" \"\"\r\nbind r \"reload\" \"usethermal\"\r\n";
    const SaveScript dupScript = pp::parseSaveScript(dupText);
    const auto dupLast = pp::profile::getLastBindRecord(dupScript, "r");
    pp::require(dupLast.has_value() && dupLast->primaryCommand == "reload" &&
                    dupLast->secondaryCommand == "usethermal",
                "duplicate bind uses last-wins");
    pp::require(pp::profile::listBindRecords(dupScript).size() == 1u,
                "listBindRecords deduplicates keys");

    // Validation errors.
    expectThrow([&] { pp::profile::upsertBindRecord(script, "", "reload"); },
                "empty bind key must fail");
    expectThrow([&] { pp::profile::upsertBindRecord(script, "a b", "reload"); },
                "whitespace bind key must fail");
    expectThrow([&] { pp::profile::upsertBindRecord(script, "x", "bad\"cmd"); },
                "quoted bind command with quote must fail");
    expectThrow([&] { pp::profile::upsertBindRecord(script, "x", "bad\ncmd"); },
                "bind command with newline must fail");

    // Serialize + parse round-trip preserves binds.
    const std::string serialized = pp::profile::serializeSaveScript(script);
    const SaveScript reparsed = pp::parseSaveScript(serialized);
    const auto reparsedR = pp::profile::getLastBindRecord(reparsed, "r");
    pp::require(reparsedR.has_value() && reparsedR->primaryCommand == "reload" &&
                    reparsedR->secondaryCommand == "showmission",
                "bind round-trips through serializeSaveScript/parseSaveScript");
    pp::require(pp::profile::removeBindRecord(script, "c"), "removeBindRecord removes key");
    pp::require(!pp::profile::getLastBindRecord(script, "c").has_value(),
                "removed bind is gone");

    // removeAllBindRecords clears all binds while keeping set entries.
    pp::profile::upsertSetInt(script, "cl_fov", 70, false);
    pp::profile::upsertBindRecord(script, "f", "usebinoculars", {}, true);
    pp::profile::upsertBindRecord(script, "g", "crouch", {}, true);
    std::size_t rawBindCount = 0;
    for (const auto& entry : script.entries) {
        if (entry.kind == pp::ScriptKind::bind) {
            ++rawBindCount;
        }
    }
    const std::size_t clearedScriptCount = pp::profile::removeAllBindRecords(script);
    pp::require(rawBindCount >= 2u && clearedScriptCount == rawBindCount,
                "removeAllBindRecords returns count removed");
    pp::require(pp::profile::listBindRecords(script).empty(),
                "removeAllBindRecords leaves zero bind records");
    pp::require(pp::profile::removeAllBindRecords(script) == 0u,
                "removeAllBindRecords is idempotent");
    pp::require(pp::profile::getLastSetValue(script, "cl_fov").has_value() &&
                    *pp::profile::getLastSetValue(script, "cl_fov") == "70",
                "removeAllBindRecords preserves set entries");

    // Controller + buildControlsViewModel integration with sandbox config.cfg.
    ScopedTempDir tmp("bind_helpers");
    SandboxProfileStore store(SandboxRoot::fromPath(tmp.dir));
    CareerCatalog catalog;
    ScreenFlowTrace trace;
    MenuController ctrl(store, catalog);
    ctrl.setFlowTrace(&trace);

    // Preserve unrelated cvars while managing binds.
    {
        GameConfig cfg;
        cfg.setLastHunter("Rex");
        cfg.setFov(75);
        store.saveConfig(cfg);
    }

    // Direct setControlBind + secondary command + dispatchAction shortcuts.
    pp::require(ctrl.setControlBind("r", "reload").ok, "setControlBind r ok");
    pp::require(ctrl.dispatchAction("set_bind", "b=usebinoculars|usethermal").ok,
                "dispatchAction set_bind with secondary ok");
    pp::require(ctrl.dispatchAction("set_bind", "c=crouch").ok,
                "dispatchAction set_bind primary-only ok");

    const auto loadedCfg = store.loadConfig();
    pp::require(loadedCfg.lastHunter() == "Rex" && loadedCfg.fov() == 75,
                "unrelated config cvars preserved across bind edits");
    pp::require(loadedCfg.bindForKey("b").has_value() &&
                    loadedCfg.bindForKey("b")->primaryCommand == "usebinoculars" &&
                    loadedCfg.bindForKey("b")->secondaryCommand == "usethermal",
                "config persists secondary bind command");

    const auto controlsVm = ctrl.buildControlsViewModel();
    pp::require(controlsVm.summaryLines.size() == 2u &&
                    controlsVm.summaryLines[1] == "Active key binds: 3",
                "buildControlsViewModel reports active bind count");
    const auto* reloadRow = controlsVm.findRow("reload");
    pp::require(reloadRow != nullptr && reloadRow->selected && reloadRow->subtitle == "Bound: r",
                "reload row shows bound key and selected=true");
    const auto* binocRow = controlsVm.findRow("usebinoculars");
    pp::require(binocRow != nullptr && binocRow->selected && binocRow->subtitle == "Bound: b",
                "usebinoculars row shows bound key and selected=true");
    const auto* thermalRow = controlsVm.findRow("usethermal");
    pp::require(thermalRow != nullptr && thermalRow->selected && thermalRow->subtitle == "Bound: b",
                "usethermal row shows secondary bound key and selected=true");
    const auto* baitRow = controlsVm.findRow("set weapon bait");
    pp::require(baitRow != nullptr && !baitRow->selected && baitRow->subtitle == "Unbound",
                "unbound control row shows Unbound and selected=false");

    // bindForKey lookup on MenuController.
    const auto bBind = ctrl.bindForKey("b");
    pp::require(bBind.has_value() && bBind->key == "b" &&
                    bBind->primaryCommand == "usebinoculars" &&
                    bBind->secondaryCommand == "usethermal",
                "bindForKey returns active primary and secondary command");
    pp::require(!ctrl.bindForKey("z").has_value(), "bindForKey returns nullopt for unbound key");
    pp::require(!ctrl.bindForKey("   ").has_value(),
                "bindForKey returns nullopt for whitespace key");

    // unbind_command promotes secondary command to primary when only primary matches.
    pp::require(ctrl.dispatchAction("unbind_command", "usebinoculars").ok,
                "unbind_command usebinoculars ok");
    const auto bPromoted = ctrl.bindForKey("b");
    pp::require(bPromoted.has_value() && bPromoted->primaryCommand == "usethermal" &&
                    bPromoted->secondaryCommand.empty(),
                "unbind_command promotes secondary command to primary");
    pp::require(ctrl.boundKeysForCommand("usebinoculars").empty(),
                "usebinoculars no longer bound after unbind_command");
    pp::require(ctrl.boundKeysForCommand("usethermal").size() == 1u,
                "usethermal remains bound after primary unbind");
    pp::require(ctrl.unbindControlCommand("nonexistent_cmd").ok,
                "unbindControlCommand is clean no-op when command not bound");
    pp::require(ctrl.lastStatusMessage() == "No key binds found for nonexistent_cmd",
                "unbindControlCommand reports no matching binds");
    pp::require(!ctrl.unbindControlCommand("   ").ok,
                "unbindControlCommand rejects whitespace command");

    // Restore b dual-bind for the remove_bind check below.
    pp::require(ctrl.setControlBind("b", "usebinoculars", "usethermal").ok,
                "restore b bind ok");

    // Remove bind via dispatchAction and direct call.
    pp::require(ctrl.dispatchAction("remove_bind", "b").ok, "remove_bind b ok");
    pp::require(!store.loadConfig().bindForKey("b").has_value(), "b removed from config");
    pp::require(!ctrl.removeControlBind("b").ok, "removing already-absent bind fails");

    // activeControlBinds + boundKeysForCommand + clear_binds action presence.
    pp::require(ctrl.activeControlBinds().size() == 2u, "activeControlBinds has 2 entries");
    const auto reloadKeys = ctrl.boundKeysForCommand("reload");
    pp::require(reloadKeys.size() == 1u && reloadKeys[0] == "r",
                "boundKeysForCommand finds reload key");
    pp::require(ctrl.boundKeysForCommand("   ").empty(),
                "boundKeysForCommand rejects whitespace command");
    const auto controlsWithBinds = ctrl.buildControlsViewModel();
    pp::require(controlsWithBinds.findAction("clear_binds") != nullptr,
                "controls view exposes clear_binds action when binds exist");

    // clear_binds via dispatchAction preserves unrelated cvars and removes action.
    pp::require(ctrl.dispatchAction("clear_binds").ok, "dispatchAction clear_binds ok");
    pp::require(ctrl.activeControlBinds().empty(), "all binds cleared from config");
    const auto cfgAfterClear = store.loadConfig();
    pp::require(cfgAfterClear.lastHunter() == "Rex" && cfgAfterClear.fov() == 75,
                "clear_binds preserves unrelated cvars");
    pp::require(ctrl.buildControlsViewModel().findAction("clear_binds") == nullptr,
                "controls view omits clear_binds action when no binds exist");
    pp::require(ctrl.clearControlBinds().ok, "clearControlBinds is idempotent");
    pp::require(ctrl.lastStatusMessage() == "No key binds to clear",
                "idempotent clearControlBinds reports no binds");

    // GameConfig::clearBinds and unbindCommand convenience helpers.
    {
        GameConfig cfg;
        cfg.setLastHunter("Rex");
        cfg.setBind("r", "reload");
        cfg.setBind("b", "usebinoculars", "usethermal");
        cfg.setBind("c", "crouch");
        pp::require(cfg.unbindCommand("usethermal") == 1u,
                    "unbindCommand clears secondary command and counts entry");
        pp::require(cfg.bindForKey("b").has_value() &&
                        cfg.bindForKey("b")->primaryCommand == "usebinoculars" &&
                        cfg.bindForKey("b")->secondaryCommand.empty(),
                    "unbindCommand preserves primary when clearing secondary");
        pp::require(cfg.unbindCommand("reload") == 1u,
                    "unbindCommand removes single-command bind entry");
        pp::require(!cfg.bindForKey("r").has_value(), "r bind removed by unbindCommand");
        pp::require(cfg.unbindCommand("") == 0u, "unbindCommand empty is no-op");
        pp::require(cfg.clearBinds() == 2u, "GameConfig::clearBinds returns removed count");
        pp::require(cfg.binds().empty(), "GameConfig::clearBinds empties binds");
        pp::require(cfg.lastHunter() == "Rex", "GameConfig::clearBinds preserves cvars");
    }

    // Callbox command in kDefaultControlBindings and findControlLabel helper.
    pp::require(pp::ui::kDefaultControlBindings.size() == 10u,
                "kDefaultControlBindings includes callbox entry");
    pp::require(pp::ui::findControlCommand("Call Box") == pp::ui::kControlCallboxCmd,
                "findControlCommand resolves Call Box to set weapon callbox");
    pp::require(pp::ui::findControlLabel(pp::ui::kControlCallboxCmd) == "Call Box",
                "findControlLabel resolves set weapon callbox");
    pp::require(pp::ui::findControlLabel(pp::ui::kControlReloadCmd) ==
                    pp::ui::kControlReloadWeaponLabel,
                "findControlLabel resolves reload");
    pp::require(pp::ui::findControlLabel("unknown_cmd").empty(),
                "findControlLabel returns empty for unknown command");

    // GameConfig::keysForCommand and remapBindKey convenience helpers.
    {
        GameConfig cfg;
        cfg.setBind("r", "reload");
        cfg.setBind("b", "usebinoculars", "usethermal");
        cfg.setBind("b", "usebinoculars", "usenightvision");
        const auto binocKeys = cfg.keysForCommand("usebinoculars");
        pp::require(binocKeys.size() == 1u && binocKeys[0] == "b",
                    "keysForCommand uses last-wins semantics");
        pp::require(cfg.keysForCommand("usethermal").empty(),
                    "keysForCommand ignores overwritten bind entry");
        pp::require(cfg.keysForCommand("usenightvision").size() == 1u,
                    "keysForCommand finds secondary command in last-wins entry");
        pp::require(cfg.keysForCommand("").empty(), "keysForCommand empty returns empty");
        pp::require(!cfg.remapBindKey("missing", "f"),
                    "remapBindKey returns false for unbound source key");
        pp::require(cfg.remapBindKey("r", "r"),
                    "remapBindKey same-key is no-op returning true");
        pp::require(cfg.remapBindKey("r", "f"),
                    "remapBindKey moves reload bind from r to f");
        pp::require(!cfg.bindForKey("r").has_value(),
                    "old key r removed after remapBindKey");
        pp::require(cfg.bindForKey("f").has_value() &&
                        cfg.bindForKey("f")->primaryCommand == "reload",
                    "new key f carries reload command after remapBindKey");
    }

    // MenuController::remapControlBind and MainMenu remap_bind dispatchAction.
    pp::require(ctrl.setControlBind("r", "reload").ok, "set r bind for remap ok");
    pp::require(ctrl.dispatchAction("remap_bind", "r=f").ok,
                "dispatchAction remap_bind r=f ok");
    pp::require(!ctrl.bindForKey("r").has_value(), "r unbound after dispatch remap_bind");
    pp::require(ctrl.bindForKey("f").has_value() &&
                    ctrl.bindForKey("f")->primaryCommand == "reload",
                "f bound to reload after dispatch remap_bind");
    pp::require(ctrl.dispatchAction("remap_bind", "f=r").ok,
                "remap f back to r ok");
    pp::require(!ctrl.remapControlBind("missing", "z").ok,
                "remapControlBind fails for unbound source key");
    pp::require(!ctrl.remapControlBind(" ", "z").ok,
                "remapControlBind rejects whitespace old key");
    pp::require(!ctrl.dispatchAction("remap_bind", "missing_equals").ok,
                "dispatchAction remap_bind rejects missing '='");
    pp::require(!ctrl.dispatchAction("remap_bind", "r=").ok,
                "dispatchAction remap_bind rejects empty new key");

    // GameConfig::bindCount / swapBindKeys and MenuController::swapControlBinds.
    {
        pp::profile::GameConfig swapCfg;
        pp::require(swapCfg.bindCount() == 0u, "empty config has 0 binds");
        swapCfg.setBind("a", "cmd_a", "alt_a");
        swapCfg.setBind("b", "cmd_b");
        swapCfg.setBind("a", "cmd_a2", "alt_a2");
        pp::require(swapCfg.bindCount() == 2u, "bindCount deduplicates last-wins per key");
        pp::require(swapCfg.swapBindKeys("a", "a"), "swapBindKeys same bound key is no-op");
        pp::require(!swapCfg.swapBindKeys("x", "y"), "swapBindKeys returns false when neither bound");
        pp::require(swapCfg.swapBindKeys("a", "b"), "swapBindKeys swaps two bound keys");
        pp::require(swapCfg.bindForKey("a")->primaryCommand == "cmd_b" &&
                        swapCfg.bindForKey("a")->secondaryCommand.empty(),
                    "key a received b's bind");
        pp::require(swapCfg.bindForKey("b")->primaryCommand == "cmd_a2" &&
                        swapCfg.bindForKey("b")->secondaryCommand == "alt_a2",
                    "key b received a's last-wins bind");
        pp::require(swapCfg.swapBindKeys("b", "z"), "swapBindKeys moves single bound key");
        pp::require(!swapCfg.bindForKey("b").has_value(), "old key cleared after single swap");
        pp::require(swapCfg.bindForKey("z")->primaryCommand == "cmd_a2",
                    "new key received moved bind");
        bool badSwapKey = false;
        try {
            (void)swapCfg.swapBindKeys("bad key", "z");
        } catch (const std::exception&) {
            badSwapKey = true;
        }
        pp::require(badSwapKey, "swapBindKeys rejects whitespace in key");
    }

    pp::require(ctrl.setControlBind("q", "set weapon callbox").ok, "bind q to callbox ok");
    pp::require(ctrl.dispatchAction("swap_binds", "r=q").ok,
                "dispatchAction swap_binds r=q ok");
    pp::require(ctrl.bindForKey("r")->primaryCommand == "set weapon callbox",
                "r now bound to callbox");
    pp::require(ctrl.bindForKey("q")->primaryCommand == "reload",
                "q now bound to reload");
    pp::require(ctrl.swapControlBinds("q", "r").ok, "swapControlBinds swaps back ok");
    pp::require(ctrl.bindForKey("r")->primaryCommand == "reload",
                "r restored to reload");
    pp::require(!ctrl.swapControlBinds("missing1", "missing2").ok,
                "swapControlBinds fails when neither key is bound");
    pp::require(!ctrl.swapControlBinds(" ", "r").ok,
                "swapControlBinds rejects whitespace key");
    pp::require(!ctrl.dispatchAction("swap_binds", "missing_equals").ok,
                "dispatchAction swap_binds rejects missing '='");
    pp::require(!ctrl.dispatchAction("swap_binds", "r=").ok,
                "dispatchAction swap_binds rejects empty second key");

    // GameConfig::hasBindKey / copyBindKey and MenuController::controlBindCount / hasControlBind / copyControlBind.
    {
        pp::profile::GameConfig copyCfg;
        pp::require(!copyCfg.hasBindKey("f"), "unbound key reports hasBindKey false");
        pp::require(!copyCfg.hasBindKey(""), "empty key reports hasBindKey false");
        pp::require(!copyCfg.copyBindKey("f", "g"), "copyBindKey returns false for unbound source");
        copyCfg.setBind("f", "usebinoculars", "usethermal");
        pp::require(copyCfg.hasBindKey("f"), "bound key reports hasBindKey true");
        pp::require(copyCfg.copyBindKey("f", "f"), "copyBindKey same bound key is no-op");
        pp::require(copyCfg.copyBindKey("f", "g"), "copyBindKey copies binding to g");
        pp::require(copyCfg.bindCount() == 2u, "copyBindKey keeps source and adds destination");
        pp::require(copyCfg.bindForKey("g")->primaryCommand == "usebinoculars" &&
                        copyCfg.bindForKey("g")->secondaryCommand == "usethermal",
                    "destination received both primary and secondary commands");
        bool badCopyKey = false;
        try {
            (void)copyCfg.copyBindKey("f", "bad key");
        } catch (const std::exception&) {
            badCopyKey = true;
        }
        pp::require(badCopyKey, "copyBindKey rejects whitespace in destination key");
    }

    pp::require(ctrl.hasControlBind("r"), "hasControlBind true for r");
    pp::require(!ctrl.hasControlBind("v"), "hasControlBind false for v");
    const std::size_t bindsBeforeCopy = ctrl.controlBindCount();
    pp::require(ctrl.dispatchAction("copy_bind", "r=v").ok,
                "dispatchAction copy_bind r=v ok");
    pp::require(ctrl.controlBindCount() == bindsBeforeCopy + 1u,
                "controlBindCount incremented after copy_bind");
    pp::require(ctrl.hasControlBind("v") &&
                    ctrl.bindForKey("v")->primaryCommand == "reload",
                "v received copied reload bind");
    pp::require(ctrl.hasControlBind("r") &&
                    ctrl.bindForKey("r")->primaryCommand == "reload",
                "source key r retained reload bind");
    pp::require(!ctrl.copyControlBind("missing", "x").ok,
                "copyControlBind fails for unbound source");
    pp::require(!ctrl.copyControlBind(" ", "x").ok,
                "copyControlBind rejects whitespace source");
    pp::require(!ctrl.dispatchAction("copy_bind", "missing_equals").ok,
                "dispatchAction copy_bind rejects missing '='");
    pp::require(!ctrl.dispatchAction("copy_bind", "r=").ok,
                "dispatchAction copy_bind rejects empty destination");

    // GameConfig::isCommandBound / replaceBindCommand unit tests.
    {
        pp::profile::GameConfig repCfg;
        repCfg.setBind("f", "reload", "crouch");
        repCfg.setBind("g", "crouch", "usethermal");
        pp::require(!repCfg.isCommandBound(""), "isCommandBound false for empty command");
        pp::require(!repCfg.isCommandBound("missing"), "isCommandBound false for unbound command");
        pp::require(repCfg.isCommandBound("crouch"), "isCommandBound true for crouch");
        pp::require(repCfg.replaceBindCommand("", "reload") == 0u,
                    "replaceBindCommand empty oldCommand is no-op");
        pp::require(repCfg.replaceBindCommand("crouch", "crouch") == 0u,
                    "replaceBindCommand same command is no-op");
        pp::require(repCfg.replaceBindCommand("missing", "showmission") == 0u,
                    "replaceBindCommand missing command returns 0");
        bool badNewCmd = false;
        try {
            (void)repCfg.replaceBindCommand("crouch", "bad\"cmd");
        } catch (const std::exception&) {
            badNewCmd = true;
        }
        pp::require(badNewCmd, "replaceBindCommand rejects quotes for quoted bind slot");
        pp::require(repCfg.isCommandBound("crouch"),
                    "failed replaceBindCommand did not mutate existing binds");
        pp::require(repCfg.replaceBindCommand("crouch", "showmission") == 2u,
                    "replaceBindCommand updates both primary and secondary slots");
        pp::require(!repCfg.isCommandBound("crouch"),
                    "old command no longer bound after replaceBindCommand");
        pp::require(repCfg.isCommandBound("showmission"),
                    "new command is bound after replaceBindCommand");
        pp::require(repCfg.bindForKey("f")->secondaryCommand == "showmission",
                    "f secondary command replaced");
        pp::require(repCfg.bindForKey("g")->primaryCommand == "showmission",
                    "g primary command replaced");
    }

    // MenuController::isControlCommandBound / replaceControlCommand / replace_bind_command.
    pp::require(ctrl.isControlCommandBound("reload"),
                "isControlCommandBound true for reload");
    pp::require(!ctrl.isControlCommandBound("usenightvision"),
                "isControlCommandBound false for unbound command");
    pp::require(ctrl.dispatchAction("replace_bind_command", "reload=showmission").ok,
                "dispatchAction replace_bind_command reload=showmission ok");
    pp::require(!ctrl.isControlCommandBound("reload"),
                "reload no longer bound after replace_bind_command");
    pp::require(ctrl.isControlCommandBound("showmission"),
                "showmission bound after replace_bind_command");
    pp::require(ctrl.bindForKey("r")->primaryCommand == "showmission" &&
                    ctrl.bindForKey("v")->primaryCommand == "showmission",
                "both r and v updated to showmission");
    pp::require(ctrl.replaceControlCommand("showmission", "reload").ok,
                "replaceControlCommand restores reload");
    pp::require(ctrl.replaceControlCommand("never_bound", "reload").ok,
                "replaceControlCommand succeeds with zero updates for unbound command");
    pp::require(!ctrl.replaceControlCommand(" ", "reload").ok,
                "replaceControlCommand rejects whitespace old command");
    pp::require(!ctrl.replaceControlCommand("reload", "").ok,
                "replaceControlCommand rejects empty new command");
    pp::require(!ctrl.dispatchAction("replace_bind_command", "missing_equals").ok,
                "dispatchAction replace_bind_command rejects missing '='");
    pp::require(!ctrl.dispatchAction("replace_bind_command", "reload=").ok,
                "dispatchAction replace_bind_command rejects empty new command");

    // countBindsForCommand / listBindCommands / clearSecondaryBind / custom rows in buildControlsView.
    {
        pp::profile::GameConfig extCfg;
        extCfg.setBind("f", "reload", "custom_cam");
        extCfg.setBind("g", "reload", "crouch");
        extCfg.setBind("h", "custom_cam", "");
        pp::require(extCfg.bindCountForCommand("") == 0u,
                    "bindCountForCommand returns 0 for empty command");
        pp::require(extCfg.bindCountForCommand("reload") == 2u,
                    "bindCountForCommand counts reload across two keys");
        pp::require(extCfg.bindCountForCommand("custom_cam") == 2u,
                    "bindCountForCommand counts custom_cam across primary and secondary");
        const auto cmds = extCfg.bindCommands();
        pp::require(cmds.size() == 3u && cmds[0] == "reload" &&
                        cmds[1] == "custom_cam" && cmds[2] == "crouch",
                    "bindCommands returns unique commands in first-seen order");
        pp::require(!extCfg.clearSecondaryBind(""), "clearSecondaryBind false for empty key");
        pp::require(!extCfg.clearSecondaryBind("missing"),
                    "clearSecondaryBind false for missing key");
        pp::require(!extCfg.clearSecondaryBind("h"),
                    "clearSecondaryBind false when secondary already empty");
        pp::require(extCfg.clearSecondaryBind("f"),
                    "clearSecondaryBind true when secondary exists");
        pp::require(extCfg.bindForKey("f")->primaryCommand == "reload" &&
                        extCfg.bindForKey("f")->secondaryCommand.empty(),
                    "clearSecondaryBind preserves primary and clears secondary");
    }

    // MenuController::controlBindCountForCommand / boundControlCommands / clearSecondaryControlBind / custom Controls row.
    pp::require(ctrl.setControlBind("k", "crouch", "custom_zoom").ok,
                "setControlBind k with custom secondary ok");
    pp::require(ctrl.controlBindCountForCommand("reload") == 2u,
                "controlBindCountForCommand returns 2 for reload");
    pp::require(ctrl.controlBindCountForCommand("custom_zoom") == 1u,
                "controlBindCountForCommand returns 1 for custom_zoom");
    {
        const auto ctrlCmds = ctrl.boundControlCommands();
        pp::require(std::find(ctrlCmds.begin(), ctrlCmds.end(), "custom_zoom") != ctrlCmds.end(),
                    "boundControlCommands includes custom_zoom");
        const auto vmWithCustom = ctrl.buildControlsViewModel();
        bool foundCustomRow = false;
        for (const auto& row : vmWithCustom.rows) {
            if (row.id == "custom_zoom") {
                foundCustomRow = true;
                pp::require(row.selected && row.subtitle == "Custom bind: k",
                            "custom bind surfaced in buildControlsViewModel");
            }
        }
        pp::require(foundCustomRow, "buildControlsViewModel surfaces custom bind row");
    }
    pp::require(ctrl.dispatchAction("clear_secondary_bind", "k").ok,
                "dispatchAction clear_secondary_bind k ok");
    pp::require(ctrl.bindForKey("k")->primaryCommand == "crouch" &&
                    ctrl.bindForKey("k")->secondaryCommand.empty(),
                "clear_secondary_bind cleared secondary while keeping primary");
    pp::require(ctrl.clearSecondaryControlBind("k").ok,
                "clearSecondaryControlBind succeeds as no-op when already empty");
    pp::require(ctrl.removeControlBind("k").ok, "removeControlBind k cleanup ok");
    pp::require(!ctrl.clearSecondaryControlBind(" ").ok,
                "clearSecondaryControlBind rejects whitespace key");
    pp::require(!ctrl.dispatchAction("clear_secondary_bind", "").ok,
                "dispatchAction clear_secondary_bind rejects empty key");

    // GameConfig::hasSecondaryBind / setSecondaryBind / promoteSecondaryBind unit tests.
    {
        pp::profile::GameConfig secCfg;
        secCfg.setBind("f", "reload", "");
        pp::require(!secCfg.hasSecondaryBind(""), "hasSecondaryBind false for empty key");
        pp::require(!secCfg.hasSecondaryBind("missing"),
                    "hasSecondaryBind false for unbound key");
        pp::require(!secCfg.hasSecondaryBind("f"),
                    "hasSecondaryBind false when secondary is empty");
        pp::require(!secCfg.setSecondaryBind("", "crouch"),
                    "setSecondaryBind false for empty key");
        pp::require(!secCfg.setSecondaryBind("missing", "crouch"),
                    "setSecondaryBind false for unbound key");
        bool badSecCmd = false;
        try {
            (void)secCfg.setSecondaryBind("f", "bad\"cmd");
        } catch (const std::exception&) {
            badSecCmd = true;
        }
        pp::require(badSecCmd, "setSecondaryBind rejects quotes for quoted bind slot");
        pp::require(secCfg.setSecondaryBind("f", "crouch"),
                    "setSecondaryBind updates existing bind");
        pp::require(secCfg.hasSecondaryBind("f"),
                    "hasSecondaryBind true after setSecondaryBind");
        pp::require(secCfg.bindForKey("f")->primaryCommand == "reload" &&
                        secCfg.bindForKey("f")->secondaryCommand == "crouch",
                    "setSecondaryBind preserved primary and updated secondary");
        pp::require(!secCfg.promoteSecondaryBind(""),
                    "promoteSecondaryBind false for empty key");
        pp::require(!secCfg.promoteSecondaryBind("missing"),
                    "promoteSecondaryBind false for unbound key");
        pp::require(secCfg.promoteSecondaryBind("f"),
                    "promoteSecondaryBind true when secondary exists");
        pp::require(secCfg.bindForKey("f")->primaryCommand == "crouch" &&
                        secCfg.bindForKey("f")->secondaryCommand.empty(),
                    "promoteSecondaryBind promoted secondary to primary and cleared secondary");
        pp::require(!secCfg.promoteSecondaryBind("f"),
                    "promoteSecondaryBind false when secondary already empty");
    }

    // MenuController::hasSecondaryControlBind / setSecondaryControlBind / promoteSecondaryControlBind.
    pp::require(ctrl.setControlBind("j", "reload", "").ok,
                "setControlBind j without secondary ok");
    pp::require(!ctrl.hasSecondaryControlBind("j"),
                "hasSecondaryControlBind false before set_secondary_bind");
    pp::require(ctrl.dispatchAction("set_secondary_bind", "j=crouch").ok,
                "dispatchAction set_secondary_bind j=crouch ok");
    pp::require(ctrl.hasSecondaryControlBind("j"),
                "hasSecondaryControlBind true after set_secondary_bind");
    pp::require(ctrl.bindForKey("j")->primaryCommand == "reload" &&
                    ctrl.bindForKey("j")->secondaryCommand == "crouch",
                "set_secondary_bind updated only secondary slot");
    pp::require(ctrl.dispatchAction("promote_secondary_bind", "j").ok,
                "dispatchAction promote_secondary_bind j ok");
    pp::require(!ctrl.hasSecondaryControlBind("j"),
                "hasSecondaryControlBind false after promote_secondary_bind");
    pp::require(ctrl.bindForKey("j")->primaryCommand == "crouch" &&
                    ctrl.bindForKey("j")->secondaryCommand.empty(),
                "promote_secondary_bind moved secondary to primary");
    pp::require(!ctrl.promoteSecondaryControlBind("j").ok,
                "promoteSecondaryControlBind fails when secondary is empty");
    pp::require(!ctrl.promoteSecondaryControlBind(" ").ok,
                "promoteSecondaryControlBind rejects whitespace key");
    pp::require(!ctrl.setSecondaryControlBind(" ", "crouch").ok,
                "setSecondaryControlBind rejects whitespace key");
    pp::require(!ctrl.setSecondaryControlBind("j", "").ok,
                "setSecondaryControlBind rejects empty secondary command");
    pp::require(!ctrl.setSecondaryControlBind("unbound_key", "crouch").ok,
                "setSecondaryControlBind fails for unbound key");
    pp::require(!ctrl.dispatchAction("set_secondary_bind", "missing_equals").ok,
                "dispatchAction set_secondary_bind rejects missing '='");
    pp::require(!ctrl.dispatchAction("set_secondary_bind", "j=").ok,
                "dispatchAction set_secondary_bind rejects empty secondary command");
    pp::require(!ctrl.dispatchAction("promote_secondary_bind", "").ok,
                "dispatchAction promote_secondary_bind rejects empty key");
    pp::require(ctrl.removeControlBind("j").ok, "removeControlBind j cleanup ok");

    // Error paths.
    const std::size_t failuresBefore = trace.failureCount();
    pp::require(!ctrl.setControlBind("", "reload").ok, "empty key fails");
    pp::require(!ctrl.setControlBind("   ", "reload").ok, "whitespace key fails");
    pp::require(!ctrl.setControlBind("x", "").ok, "empty command fails");
    pp::require(!ctrl.setControlBind("bad key", "reload").ok, "space in key fails");
    pp::require(!ctrl.dispatchAction("set_bind", "missing_equals").ok, "missing '=' fails");
    pp::require(!ctrl.dispatchAction("set_bind", "=reload").ok, "empty key in payload fails");
    pp::require(!ctrl.dispatchAction("set_bind", "k=").ok, "empty cmd in payload fails");
    pp::require(!ctrl.removeControlBind("").ok, "empty remove key fails");
    pp::require(trace.failureCount() == failuresBefore + 8u,
                "all 8 bind error paths recorded in trace");
}

void testLayoutRecordHelpersAndGameConfig() {
    using namespace pp::profile;

    // Seed authentic layout directives alongside set/bind entries.
    pp::SaveScript script = pp::parseSaveScript(
        "-- layout test\r\n"
        "set cl_fov 70\r\n"
        "bind f \"reload\" \"\"\r\n"
        "layout s screen:mainmenu mainmenu.scr\r\n"
        "layout s screen:mission_select screens.scr:choosemission\r\n"
        "layout h screen:mainmenu mainmenu.scr\r\n"
        "layout s gameinfo screens.scr:trophyroominfo\r\n");

    const auto mainMatches = findLayoutRecords(script, "screen:mainmenu");
    pp::require(mainMatches.size() == 2u, "findLayoutRecords returns both mainmenu entries");
    pp::require(mainMatches[0].mode == "s" && mainMatches[1].mode == "h",
                "findLayoutRecords preserves source order");

    const auto lastMain = getLastLayoutRecord(script, "screen:mainmenu");
    pp::require(lastMain.has_value() && lastMain->mode == "h" &&
                    lastMain->screenRef == "mainmenu.scr",
                "getLastLayoutRecord applies last-wins semantics");
    pp::require(!getLastLayoutRecord(script, "nonexistent").has_value(),
                "getLastLayoutRecord returns nullopt for missing target");

    const auto unique = listLayoutRecords(script);
    pp::require(unique.size() == 3u, "listLayoutRecords deduplicates by target");
    pp::require(countLayoutRecords(script) == 3u, "countLayoutRecords matches unique count");
    pp::require(unique[0].target == "screen:mainmenu" && unique[0].mode == "h",
                "listLayoutRecords updates mode in place for duplicate target");

    // Upsert updates existing last duplicate target; appends for new target.
    upsertLayoutRecord(script, "s", "screen:mainmenu", "mainmenu_alt.scr", false);
    pp::require(findLayoutRecords(script, "screen:mainmenu").size() == 2u,
                "upsertLayoutRecord updates last duplicate instead of appending");
    pp::require(getLastLayoutRecord(script, "screen:mainmenu")->screenRef == "mainmenu_alt.scr",
                "upsertLayoutRecord updated screenRef");

    upsertLayoutRecord(script, "s", "screen:dinopedia_screen", "screens.scr:dinopedia", false);
    pp::require(countLayoutRecords(script) == 4u, "upsertLayoutRecord appends new target");

    // Serialization round-trip preserves layout entries.
    const std::string serialized = serializeSaveScript(script);
    const pp::SaveScript reparsed = pp::parseSaveScript(serialized);
    pp::require(countLayoutRecords(reparsed) == 4u, "layout round-trip preserves count");
    pp::require(getLastLayoutRecord(reparsed, "screen:dinopedia_screen")->screenRef ==
                    "screens.scr:dinopedia",
                "layout round-trip preserves dinopedia entry");

    // GameConfig wrapper methods.
    GameConfig cfg;
    cfg.script = script;
    pp::require(cfg.layoutCount() == 4u, "GameConfig::layoutCount ok");
    pp::require(cfg.layouts().size() == 4u, "GameConfig::layouts ok");
    pp::require(cfg.layoutForTarget("gameinfo")->screenRef == "screens.scr:trophyroominfo",
                "GameConfig::layoutForTarget ok");

    cfg.setLayout("h", "create_hunter", "screens.scr:confirmdeletehunter");
    pp::require(cfg.layoutCount() == 5u, "GameConfig::setLayout appends");
    pp::require(cfg.removeLayout("screen:mainmenu"), "GameConfig::removeLayout removes duplicates");
    pp::require(!cfg.removeLayout("screen:mainmenu"), "second removeLayout returns false");
    pp::require(cfg.layoutCount() == 4u, "count after removeLayout");

    const std::size_t cleared = cfg.clearLayouts();
    pp::require(cleared == 4u, "GameConfig::clearLayouts removes remaining 4 entries");
    pp::require(cfg.layoutCount() == 0u, "layoutCount is 0 after clearLayouts");
    pp::require(cfg.fov() == std::optional<std::int32_t>(70),
                "clearLayouts preserves set entries");
    pp::require(cfg.hasBindKey("f"), "clearLayouts preserves bind entries");

    // Validation error paths.
    auto expectThrows = [](auto fn, const char* msg) {
        bool threw = false;
        try {
            fn();
        } catch (const std::exception&) {
            threw = true;
        }
        pp::require(threw, msg);
    };
    expectThrows([&]() { upsertLayoutRecord(script, "", "target", "ref"); },
                 "empty mode throws");
    expectThrows([&]() { upsertLayoutRecord(script, "s w", "target", "ref"); },
                 "whitespace in mode throws");
    expectThrows([&]() { upsertLayoutRecord(script, "s", "", "ref"); },
                 "empty target throws");
    expectThrows([&]() { upsertLayoutRecord(script, "s", "bad target", "ref", false); },
                 "whitespace in unquoted target throws");
    expectThrows([&]() { upsertLayoutRecord(script, "s", "target", "", false); },
                 "empty screenRef throws");
    expectThrows([&]() { upsertLayoutRecord(script, "s", "target", "bad ref", false); },
                 "whitespace in unquoted screenRef throws");
    expectThrows([&]() { upsertLayoutRecord(script, "s", "tar\"get", "ref", true); },
                 "quote in quoted target throws");
}

void testMenuControllerLayoutDirectives() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("controller_layouts");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    ScreenFlowTrace trace;
    MenuController ctrl(store, catalog);
    ctrl.setFlowTrace(&trace);

    pp::require(ctrl.layoutCount() == 0u, "initially no layouts");
    pp::require(ctrl.activeLayouts().empty(), "activeLayouts empty initially");
    pp::require(!ctrl.layoutForTarget("screen:mainmenu").has_value(),
                "layoutForTarget returns nullopt initially");

    // Seed a cvar and a bind so we can verify layout operations preserve them.
    pp::require(ctrl.setSettingInt("cl_fov", 85).ok, "seed cl_fov");
    pp::require(ctrl.setControlBind("f", "+attack").ok, "seed bind");

    // Direct controller APIs.
    pp::require(ctrl.setLayoutDirective("s", "screen:mainmenu", "mainmenu.scr").ok,
                "setLayoutDirective mainmenu ok");
    pp::require(ctrl.setLayoutDirective("sm", "dialog:entername", "screens.scr:GetHunterName").ok,
                "setLayoutDirective sm mode ok");
    pp::require(ctrl.layoutCount() == 2u, "layoutCount is 2 after inserts");
    const auto enterName = ctrl.layoutForTarget("dialog:entername");
    pp::require(enterName.has_value() && enterName->mode == "sm" &&
                    enterName->screenRef == "screens.scr:GetHunterName",
                "layoutForTarget returns sm layout");

    // Validation failures.
    pp::require(!ctrl.setLayoutDirective("", "screen:x", "screens.scr:x").ok,
                "empty mode fails");
    pp::require(!ctrl.setLayoutDirective("s", "   ", "screens.scr:x").ok,
                "whitespace target fails");
    pp::require(!ctrl.setLayoutDirective("s", "screen:x", "").ok,
                "empty screenRef fails");
    pp::require(!ctrl.removeLayoutDirective("").ok, "empty removeLayoutDirective fails");
    pp::require(!ctrl.removeLayoutDirective("screen:missing").ok,
                "missing target removeLayoutDirective fails");
    pp::require(!ctrl.layoutForTarget("   ").has_value(),
                "whitespace layoutForTarget returns nullopt");

    // dispatchAction shortcuts on MainMenu.
    pp::require(ctrl.dispatchAction("set_layout",
                                    "gameinfo=s|screens.scr:trophyroominfo").ok,
                "dispatch set_layout ok");
    pp::require(ctrl.layoutCount() == 3u, "layoutCount is 3 after dispatch set_layout");
    pp::require(!ctrl.dispatchAction("set_layout", "missing_eq").ok,
                "dispatch set_layout rejects missing '='");
    pp::require(!ctrl.dispatchAction("set_layout", "gameinfo=missing_pipe").ok,
                "dispatch set_layout rejects missing '|'");
    pp::require(!ctrl.dispatchAction("set_layout", "gameinfo= |screens.scr:x").ok,
                "dispatch set_layout rejects blank mode");

    pp::require(ctrl.dispatchAction("remove_layout", "screen:mainmenu").ok,
                "dispatch remove_layout ok");
    pp::require(ctrl.layoutCount() == 2u, "layoutCount is 2 after remove_layout");
    pp::require(!ctrl.layoutForTarget("screen:mainmenu").has_value(),
                "removed layout no longer found");

    pp::require(ctrl.dispatchAction("clear_layouts").ok, "dispatch clear_layouts ok");
    pp::require(ctrl.layoutCount() == 0u, "layoutCount is 0 after clear_layouts");
    pp::require(ctrl.loadSettings().fov == 85, "clear_layouts preserves cl_fov cvar");
    pp::require(ctrl.hasControlBind("f"), "clear_layouts preserves bind");

    // Idempotent second clear.
    pp::require(ctrl.clearLayoutDirectives().ok, "second clearLayoutDirectives ok");
    pp::require(ctrl.lastStatusMessage() == "No layout directives to clear",
                "second clearLayoutDirectives reports nothing to clear");

    // Verify trace recorded layout actions.
    bool sawSetLayout = false;
    bool sawRemoveLayout = false;
    bool sawClearLayouts = false;
    for (const auto& entry : trace.entries()) {
        if (entry.actionId == "set_layout" && entry.ok) sawSetLayout = true;
        if (entry.actionId == "remove_layout" && entry.ok) sawRemoveLayout = true;
        if (entry.actionId == "clear_layouts" && entry.ok) sawClearLayouts = true;
    }
    pp::require(sawSetLayout && sawRemoveLayout && sawClearLayouts,
                "trace recorded set_layout, remove_layout, and clear_layouts");
}

void testLayoutQueriesModeAndScreenRefRemoval() {
    using namespace pp;
    // Free functions on SaveScript.
    SaveScript script;
    profile::upsertSetRecord(script, "last_hunter", "Alex", true);
    profile::upsertBindRecord(script, "r", "reload", {}, true);
    profile::upsertLayoutRecord(script, "s", "screen:mainmenu", "mainmenu.scr", false);
    profile::upsertLayoutRecord(script, "s", "gameinfo", "screens.scr:windialog", false);
    profile::upsertLayoutRecord(script, "h", "gameinfo", "screens.scr:trophyroominfo", true);
    profile::upsertLayoutRecord(script, "sm", "dialog:entername", "screens.scr:GetHunterName", false);

    require(profile::hasLayoutTarget(script, "screen:mainmenu"),
            "hasLayoutTarget true for present target");
    require(!profile::hasLayoutTarget(script, "missing:target"),
            "hasLayoutTarget false for absent target");

    const auto sTargets = profile::findLayoutTargetsForMode(script, "s");
    require(sTargets.size() == 1u && sTargets[0] == "screen:mainmenu",
            "findLayoutTargetsForMode uses last-wins per target");
    const auto hTargets = profile::findLayoutTargetsForMode(script, "h");
    require(hTargets.size() == 1u && hTargets[0] == "gameinfo",
            "findLayoutTargetsForMode finds last-wins h target");
    const auto trophyTargets =
        profile::findLayoutTargetsForScreenRef(script, "screens.scr:trophyroominfo");
    require(trophyTargets.size() == 1u && trophyTargets[0] == "gameinfo",
            "findLayoutTargetsForScreenRef finds matching target");
    require(profile::findLayoutTargetsForScreenRef(script, "screens.scr:windialog").empty(),
            "findLayoutTargetsForScreenRef ignores shadowed earlier record");

    // setLayoutMode updates mode in place while preserving screenRef and quoted flag.
    require(profile::setLayoutMode(script, "gameinfo", "s"),
            "setLayoutMode returns true when target exists");
    auto updated = profile::getLastLayoutRecord(script, "gameinfo");
    require(updated.has_value() && updated->mode == "s" &&
                updated->screenRef == "screens.scr:trophyroominfo",
            "setLayoutMode preserves screenRef");
    require(!profile::setLayoutMode(script, "missing:target", "h"),
            "setLayoutMode returns false when target missing");

    bool threwBadMode = false;
    try {
        profile::setLayoutMode(script, "gameinfo", "s m");
    } catch (const std::exception&) {
        threwBadMode = true;
    }
    require(threwBadMode, "setLayoutMode rejects whitespace in mode");

    // removeLayoutsForScreenRef removes all records referencing screenRef, keeps set/bind.
    require(profile::removeLayoutsForScreenRef(script, "screens.scr:trophyroominfo") == 1u,
            "removeLayoutsForScreenRef removes matching record");
    require(profile::removeLayoutsForScreenRef(script, "screens.scr:nonexistent") == 0u,
            "removeLayoutsForScreenRef returns 0 when absent");
    require(profile::getLastSetValue(script, "last_hunter").value_or("") == "Alex",
            "removeLayoutsForScreenRef preserves set records");
    require(profile::hasBindKey(script, "r"),
            "removeLayoutsForScreenRef preserves bind records");

    // GameConfig wrappers.
    profile::GameConfig cfg;
    cfg.setLayout("s", "screen:mainmenu", "mainmenu.scr");
    cfg.setLayout("s", "screen:mission_select", "screens.scr:choosemission");
    cfg.setLayout("sm", "dialog:entername", "screens.scr:GetHunterName");
    require(cfg.hasLayoutTarget("screen:mainmenu"), "GameConfig::hasLayoutTarget");
    require(cfg.targetsForLayoutMode("s").size() == 2u, "GameConfig::targetsForLayoutMode");
    require(cfg.targetsForLayoutScreenRef("screens.scr:GetHunterName").size() == 1u,
            "GameConfig::targetsForLayoutScreenRef");
    require(cfg.setLayoutMode("dialog:entername", "h"), "GameConfig::setLayoutMode");
    require(cfg.layoutForTarget("dialog:entername")->mode == "h",
            "GameConfig::setLayoutMode updated mode");
    require(cfg.removeLayoutsForScreenRef("screens.scr:choosemission") == 1u,
            "GameConfig::removeLayoutsForScreenRef");

    // MenuController helpers and dispatchAction shortcuts.
    ScopedTempDir tmp("layout_queries_mode");
    auto root = profile::SandboxRoot::fromPath(tmp.dir);
    profile::SandboxProfileStore store(root);
    ui::CareerCatalog catalog;
    ui::ScreenFlowTrace trace;
    ui::MenuController ctrl(store, catalog);
    ctrl.setFlowTrace(&trace);

    require(ctrl.setLayoutDirective("s", "screen:mainmenu", "mainmenu.scr").ok,
            "seed mainmenu layout");
    require(ctrl.setLayoutDirective("sm", "dialog:entername", "screens.scr:GetHunterName").ok,
            "seed entername layout");
    require(ctrl.setLayoutDirective("s", "screen:credit_screen", "screens.scr:credits").ok,
            "seed credits layout");

    require(ctrl.hasLayoutTarget("screen:mainmenu"), "ctrl.hasLayoutTarget true");
    require(!ctrl.hasLayoutTarget(" "), "ctrl.hasLayoutTarget whitespace false");
    require(ctrl.layoutTargetsForMode("s").size() == 2u,
            "ctrl.layoutTargetsForMode returns 2 targets");
    require(ctrl.layoutTargetsForMode(" ").empty(),
            "ctrl.layoutTargetsForMode whitespace empty");
    require(ctrl.layoutTargetsForScreenRef("screens.scr:credits").size() == 1u,
            "ctrl.layoutTargetsForScreenRef finds credits");
    require(ctrl.layoutTargetsForScreenRef("").empty(),
            "ctrl.layoutTargetsForScreenRef empty returns empty");

    // set_layout_mode dispatch action & validation errors.
    require(!ctrl.dispatchAction("set_layout_mode", "dialog:entername").ok,
            "set_layout_mode rejects missing '='");
    require(!ctrl.dispatchAction("set_layout_mode", " =h").ok,
            "set_layout_mode rejects blank target");
    require(!ctrl.dispatchAction("set_layout_mode", "dialog:entername= ").ok,
            "set_layout_mode rejects blank mode");
    require(!ctrl.setLayoutMode("missing:target", "h").ok,
            "setLayoutMode fails on missing target");
    require(ctrl.dispatchAction("set_layout_mode", "dialog:entername=h").ok,
            "set_layout_mode updates mode via dispatchAction");
    require(ctrl.layoutForTarget("dialog:entername")->mode == "h",
            "persisted layout mode updated to h");

    // remove_layouts_for_screen dispatch action & validation errors.
    require(!ctrl.removeLayoutsForScreenRef(" ").ok,
            "removeLayoutsForScreenRef rejects blank screenRef");
    require(!ctrl.dispatchAction("remove_layouts_for_screen", "screens.scr:missing").ok,
            "remove_layouts_for_screen fails when absent");
    require(ctrl.dispatchAction("remove_layouts_for_screen", "screens.scr:credits").ok,
            "remove_layouts_for_screen succeeds");
    require(!ctrl.hasLayoutTarget("screen:credit_screen"),
            "removed layout no longer present");
    require(ctrl.layoutCount() == 2u, "remaining layout count is 2");

    bool sawSetMode = false;
    bool sawRemoveForScreen = false;
    for (const auto& entry : trace.entries()) {
        if (entry.actionId == "set_layout_mode" && entry.ok) sawSetMode = true;
        if (entry.actionId == "remove_layouts_for_screen" && entry.ok) sawRemoveForScreen = true;
    }
    require(sawSetMode && sawRemoveForScreen,
            "trace recorded set_layout_mode and remove_layouts_for_screen");
}

void testLayoutScreenRefCopyAndModeRemoval() {
    using namespace pp;
    // Free functions on SaveScript.
    SaveScript script;
    profile::upsertSetRecord(script, "last_hunter", "Jordan", true);
    profile::upsertBindRecord(script, "f", "use", {}, true);
    profile::upsertLayoutRecord(script, "s", "screen:mainmenu", "mainmenu.scr", false);
    profile::upsertLayoutRecord(script, "s", "gameinfo", "screens.scr:windialog", false);
    profile::upsertLayoutRecord(script, "h", "gameinfo", "screens.scr:trophyroominfo", true);
    profile::upsertLayoutRecord(script, "sm", "dialog:entername", "screens.scr:GetHunterName", false);

    // findLayoutModes / findLayoutScreenRefs use last-wins order.
    const auto modes = profile::findLayoutModes(script);
    require(modes.size() == 3u && modes[0] == "s" && modes[1] == "h" && modes[2] == "sm",
            "findLayoutModes returns unique last-wins modes in script order");
    const auto refs = profile::findLayoutScreenRefs(script);
    require(refs.size() == 3u && refs[0] == "mainmenu.scr" &&
                refs[1] == "screens.scr:trophyroominfo" &&
                refs[2] == "screens.scr:GetHunterName",
            "findLayoutScreenRefs returns unique last-wins screenRefs in script order");

    // setLayoutScreenRef preserves mode and validates input.
    require(profile::setLayoutScreenRef(script, "gameinfo", "screens.scr:missiondialog", true),
            "setLayoutScreenRef returns true when target exists");
    auto updated = profile::getLastLayoutRecord(script, "gameinfo");
    require(updated.has_value() && updated->mode == "h" &&
                updated->screenRef == "screens.scr:missiondialog",
            "setLayoutScreenRef preserves mode and updates screenRef");
    require(!profile::setLayoutScreenRef(script, "missing:target", "screens.scr:credits"),
            "setLayoutScreenRef returns false when target missing");

    bool threwBadRef = false;
    try {
        profile::setLayoutScreenRef(script, "gameinfo", "screens.scr:bad ref");
    } catch (const std::exception&) {
        threwBadRef = true;
    }
    require(threwBadRef, "setLayoutScreenRef rejects whitespace when unquoted");

    // copyLayoutRecord duplicates last-wins record with quoting preserved.
    require(profile::copyLayoutRecord(script, "gameinfo", "gameinfo_copy"),
            "copyLayoutRecord returns true when source exists");
    auto copied = profile::getLastLayoutRecord(script, "gameinfo_copy");
    require(copied.has_value() && copied->mode == "h" &&
                copied->screenRef == "screens.scr:missiondialog",
            "copyLayoutRecord copies mode and screenRef");
    require(!profile::copyLayoutRecord(script, "missing:src", "dst"),
            "copyLayoutRecord returns false when source missing");

    // removeLayoutsForMode removes matching records and preserves set/bind/other layouts.
    require(profile::removeLayoutsForMode(script, "h") == 2u,
            "removeLayoutsForMode removes both h layout records");
    require(profile::removeLayoutsForMode(script, "zz") == 0u,
            "removeLayoutsForMode returns 0 when mode absent");
    require(!profile::hasLayoutTarget(script, "gameinfo_copy"),
            "removeLayoutsForMode removed gameinfo_copy");
    require(profile::hasLayoutTarget(script, "screen:mainmenu"),
            "removeLayoutsForMode preserved s layout");
    require(profile::getLastSetValue(script, "last_hunter").value_or("") == "Jordan",
            "removeLayoutsForMode preserved set records");
    require(profile::hasBindKey(script, "f"),
            "removeLayoutsForMode preserved bind records");

    // GameConfig wrappers.
    profile::GameConfig cfg;
    cfg.setLayout("s", "screen:mainmenu", "mainmenu.scr");
    cfg.setLayout("s", "screen:mission_select", "screens.scr:choosemission");
    cfg.setLayout("sm", "dialog:entername", "screens.scr:GetHunterName");
    require(cfg.layoutModes().size() == 2u, "GameConfig::layoutModes");
    require(cfg.layoutScreenRefs().size() == 3u, "GameConfig::layoutScreenRefs");
    require(cfg.setLayoutScreenRef("screen:mission_select", "screens.scr:credits"),
            "GameConfig::setLayoutScreenRef");
    require(cfg.layoutForTarget("screen:mission_select")->screenRef == "screens.scr:credits",
            "GameConfig::setLayoutScreenRef updated screenRef");
    require(cfg.copyLayout("dialog:entername", "dialog:confirm"),
            "GameConfig::copyLayout");
    require(cfg.layoutForTarget("dialog:confirm")->mode == "sm",
            "GameConfig::copyLayout preserved mode");
    require(cfg.removeLayoutsForMode("sm") == 2u,
            "GameConfig::removeLayoutsForMode removed both sm records");

    // MenuController helpers and dispatchAction shortcuts.
    ScopedTempDir tmp("layout_screen_copy_mode");
    auto root = profile::SandboxRoot::fromPath(tmp.dir);
    profile::SandboxProfileStore store(root);
    ui::CareerCatalog catalog;
    ui::ScreenFlowTrace trace;
    ui::MenuController ctrl(store, catalog);
    ctrl.setFlowTrace(&trace);

    require(ctrl.setLayoutDirective("s", "screen:mainmenu", "mainmenu.scr").ok,
            "seed mainmenu layout");
    require(ctrl.setLayoutDirective("sm", "dialog:entername", "screens.scr:GetHunterName").ok,
            "seed entername layout");
    require(ctrl.setLayoutDirective("h", "gameinfo", "screens.scr:trophyroominfo").ok,
            "seed gameinfo layout");

    require(ctrl.layoutModes().size() == 3u, "ctrl.layoutModes returns 3 modes");
    require(ctrl.layoutScreenRefs().size() == 3u, "ctrl.layoutScreenRefs returns 3 refs");

    // set_layout_screen dispatch action & validation errors.
    require(!ctrl.dispatchAction("set_layout_screen", "gameinfo").ok,
            "set_layout_screen rejects missing '='");
    require(!ctrl.dispatchAction("set_layout_screen", " =screens.scr:credits").ok,
            "set_layout_screen rejects blank target");
    require(!ctrl.dispatchAction("set_layout_screen", "gameinfo= ").ok,
            "set_layout_screen rejects blank screenRef");
    require(!ctrl.setLayoutScreenRef("missing:target", "screens.scr:credits").ok,
            "setLayoutScreenRef fails on missing target");
    require(ctrl.dispatchAction("set_layout_screen", "gameinfo=screens.scr:missiondialog").ok,
            "set_layout_screen succeeds");
    require(ctrl.layoutForTarget("gameinfo")->screenRef == "screens.scr:missiondialog",
            "persisted layout screenRef updated");
    require(ctrl.layoutForTarget("gameinfo")->mode == "h",
            "persisted layout mode preserved");

    // copy_layout dispatch action & validation errors.
    require(!ctrl.dispatchAction("copy_layout", "gameinfo").ok,
            "copy_layout rejects missing '='");
    require(!ctrl.dispatchAction("copy_layout", " =dst").ok,
            "copy_layout rejects blank source");
    require(!ctrl.dispatchAction("copy_layout", "gameinfo= ").ok,
            "copy_layout rejects blank dest");
    require(!ctrl.copyLayoutDirective("missing:src", "dst").ok,
            "copyLayoutDirective fails on missing source");
    require(ctrl.dispatchAction("copy_layout", "gameinfo=gameinfo_backup").ok,
            "copy_layout succeeds");
    require(ctrl.hasLayoutTarget("gameinfo_backup"),
            "copy_layout created destination target");
    require(ctrl.layoutForTarget("gameinfo_backup")->screenRef == "screens.scr:missiondialog",
            "copy_layout preserved screenRef");

    // remove_layouts_for_mode dispatch action & validation errors.
    require(!ctrl.removeLayoutsForMode(" ").ok,
            "removeLayoutsForMode rejects blank mode");
    require(!ctrl.dispatchAction("remove_layouts_for_mode", "zz").ok,
            "remove_layouts_for_mode fails when mode absent");
    require(ctrl.dispatchAction("remove_layouts_for_mode", "h").ok,
            "remove_layouts_for_mode succeeds");
    require(!ctrl.hasLayoutTarget("gameinfo") && !ctrl.hasLayoutTarget("gameinfo_backup"),
            "remove_layouts_for_mode removed all h layouts");
    require(ctrl.hasLayoutTarget("screen:mainmenu") && ctrl.hasLayoutTarget("dialog:entername"),
            "remove_layouts_for_mode preserved other layouts");

    // Verify trace recorded all three actions.
    bool sawSetScreen = false;
    bool sawCopy = false;
    bool sawRemoveMode = false;
    for (const auto& entry : trace.entries()) {
        if (entry.actionId == "set_layout_screen" && entry.ok) {
            sawSetScreen = true;
        } else if (entry.actionId == "copy_layout" && entry.ok) {
            sawCopy = true;
        } else if (entry.actionId == "remove_layouts_for_mode" && entry.ok) {
            sawRemoveMode = true;
        }
    }
    require(sawSetScreen && sawCopy && sawRemoveMode,
            "trace recorded set_layout_screen, copy_layout, and remove_layouts_for_mode");
}

void testLayoutRemapSwapAndViewModel() {
    using namespace pp;
    using namespace pp::profile;
    using namespace pp::ui;

    // 1. Free-function remapLayoutTarget / swapLayoutTargets with quoting & set/bind preservation.
    SaveScript script = parseSaveScript(
        "set cl_fov 75\r\n"
        "bind SPACE \"+jump\" \"\"\r\n"
        "layout s screen:mainmenu mainmenu.scr\r\n"
        "layout h \"quoted:target\" \"screens.scr:quoted\"\r\n"
        "layout s gameinfo screens.scr:missionstartdialog\r\n");

    require(!remapLayoutTarget(script, "missing:target", "new:target"),
            "remapLayoutTarget returns false when source missing");
    require(remapLayoutTarget(script, "screen:mainmenu", "screen:mainmenu"),
            "remapLayoutTarget returns true on self-remap when present");
    require(remapLayoutTarget(script, "quoted:target", "quoted:moved"),
            "remapLayoutTarget succeeds on quoted record");
    require(!hasLayoutTarget(script, "quoted:target"), "old quoted target removed");
    const auto moved = getLastLayoutRecord(script, "quoted:moved");
    require(moved.has_value() && moved->mode == "h" &&
                moved->screenRef == "screens.scr:quoted",
            "remapped quoted target preserves mode and screenRef");
    {
        const std::string out = serializeSaveScript(script);
        require(out.find("layout h \"quoted:moved\" \"screens.scr:quoted\"") != std::string::npos,
                "remapLayoutTarget preserves quoting style");
    }

    // Validation failures.
    auto expectThrow = [](auto fn, const char* msg) {
        bool threw = false;
        try {
            fn();
        } catch (const std::exception&) {
            threw = true;
        }
        require(threw, msg);
    };
    expectThrow([&]() { (void)remapLayoutTarget(script, "", "x"); },
                "remapLayoutTarget rejects empty oldTarget");
    expectThrow([&]() { (void)remapLayoutTarget(script, "x", "bad target"); },
                "remapLayoutTarget rejects whitespace in newTarget");
    expectThrow([&]() { (void)swapLayoutTargets(script, "bad\"a", "b"); },
                "swapLayoutTargets rejects quote in targetA");
    expectThrow([&]() { (void)swapLayoutTargets(script, "a", ""); },
                "swapLayoutTargets rejects empty targetB");

    require(!swapLayoutTargets(script, "nopeA", "nopeB"),
            "swapLayoutTargets returns false when neither target exists");
    require(swapLayoutTargets(script, "screen:mainmenu", "screen:mainmenu"),
            "swapLayoutTargets returns true on self-swap when present");
    require(swapLayoutTargets(script, "screen:mainmenu", "gameinfo"),
            "swapLayoutTargets swaps two existing targets");
    const auto afterA = getLastLayoutRecord(script, "screen:mainmenu");
    const auto afterB = getLastLayoutRecord(script, "gameinfo");
    require(afterA.has_value() && afterA->screenRef == "screens.scr:missionstartdialog",
            "targetA received targetB screenRef");
    require(afterB.has_value() && afterB->screenRef == "mainmenu.scr",
            "targetB received targetA screenRef");
    // Single-sided swap moves the existing record.
    require(swapLayoutTargets(script, "gameinfo", "screen:moved_only"),
            "swapLayoutTargets moves single existing record");
    require(!hasLayoutTarget(script, "gameinfo"), "old single-sided target removed");
    require(hasLayoutTarget(script, "screen:moved_only"), "new single-sided target created");
    require(getLastSetInt(script, "cl_fov") == 75, "set record preserved");
    require(hasBindKey(script, "SPACE"), "bind record preserved");

    // 2. GameConfig wrappers.
    GameConfig cfg;
    cfg.setLayout("s", "screen:a", "a.scr");
    cfg.setLayout("h", "screen:b", "b.scr");
    require(cfg.remapLayoutTarget("screen:a", "screen:a2"), "GameConfig::remapLayoutTarget works");
    require(cfg.swapLayoutTargets("screen:a2", "screen:b"), "GameConfig::swapLayoutTargets works");
    require(cfg.layoutForTarget("screen:a2").value().screenRef == "b.scr",
            "GameConfig swap swapped screen:a2");
    require(cfg.layoutForTarget("screen:b").value().screenRef == "a.scr",
            "GameConfig swap swapped screen:b");

    // 3. buildLayoutsView() pure builder.
    const ScreenViewModel emptyVm = buildLayoutsView();
    require(emptyVm.screenKey == "layouts" && emptyVm.title == "Layouts",
            "empty buildLayoutsView metadata");
    require(emptyVm.rows.empty(), "empty buildLayoutsView has no rows");
    require(emptyVm.findAction("clear_layouts") == nullptr,
            "empty buildLayoutsView omits clear_layouts");
    require(emptyVm.findAction("back") != nullptr, "empty buildLayoutsView has back");

    const ScreenViewModel popVm = buildLayoutsView({
        {"s", "screen:mainmenu", "mainmenu.scr"},
        {"h", "create_hunter", "screens.scr:confirmdeletehunter"},
        {"s", "   ", "ignored.scr"},
    });
    require(popVm.rows.size() == 2u, "buildLayoutsView skips whitespace-only target");
    require(popVm.rows[0].subtitle == "Show" && popVm.rows[0].selected,
            "show mode row subtitle and selected state");
    require(popVm.rows[1].subtitle == "Hide" && !popVm.rows[1].selected,
            "hide mode row subtitle and selected state");
    require(popVm.findAction("clear_layouts") != nullptr,
            "populated buildLayoutsView includes clear_layouts");

    // 4. MenuController helpers, buildLayoutsViewModel(), dispatchAction(), and ScreenFlowTrace.
    const auto tmpDir = std::filesystem::temp_directory_path() /
                        "pp_menus_saves_layout_remap_swap_test";
    std::filesystem::remove_all(tmpDir);
    SandboxProfileStore store(SandboxRoot::fromPath(tmpDir));
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    require(ctrl.setLayoutDirective("s", "screen:mainmenu", "mainmenu.scr").ok,
            "set initial mainmenu layout");
    require(ctrl.setLayoutDirective("h", "gameinfo", "screens.scr:missiondialog").ok,
            "set initial gameinfo layout");
    require(ctrl.dispatchAction("remap_layout", "screen:mainmenu=screen:home").ok,
            "dispatchAction remap_layout succeeds");
    require(!ctrl.dispatchAction("remap_layout", "bad_payload").ok,
            "dispatchAction remap_layout rejects missing '='");
    require(!ctrl.dispatchAction("remap_layout", " =dest").ok,
            "dispatchAction remap_layout rejects empty oldTarget");
    require(ctrl.dispatchAction("swap_layouts", "screen:home=gameinfo").ok,
            "dispatchAction swap_layouts succeeds");
    require(!ctrl.dispatchAction("swap_layouts", "missing_eq").ok,
            "dispatchAction swap_layouts rejects missing '='");
    require(!ctrl.dispatchAction("swap_layouts", "src= ").ok,
            "dispatchAction swap_layouts rejects empty targetB");

    const ScreenViewModel ctrlVm = ctrl.buildLayoutsViewModel();
    require(ctrlVm.rows.size() == 2u, "buildLayoutsViewModel returns 2 rows");
    require(ctrl.layoutForTarget("screen:home").value().screenRef == "screens.scr:missiondialog",
            "swapped screen:home persisted");
    require(ctrl.layoutForTarget("gameinfo").value().screenRef == "mainmenu.scr",
            "swapped gameinfo persisted");

    // Corrupt config.cfg fallback in buildLayoutsViewModel().
    store.root().writeTextFileAtomic(store.root().resolveChild(kConfigFileName),
                                     "set broken \"unterminated\r\n");
    const ScreenViewModel fallbackVm = ctrl.buildLayoutsViewModel();
    require(fallbackVm.rows.empty(), "buildLayoutsViewModel falls back to empty on corrupt config");

    bool sawRemap = false;
    bool sawSwap = false;
    for (const auto& entry : trace.entries()) {
        if (entry.actionId == "remap_layout" && entry.ok) {
            sawRemap = true;
        } else if (entry.actionId == "swap_layouts" && entry.ok) {
            sawSwap = true;
        }
    }
    require(sawRemap && sawSwap, "trace recorded remap_layout and swap_layouts");
    std::filesystem::remove_all(tmpDir);
}

void testLayoutBulkOpsToggleAndModalMode() {
    using namespace pp;
    using namespace pp::profile;
    using namespace pp::ui;

    // 1. SaveScript free functions: query counts, replace, and toggle.
    SaveScript s;
    upsertSetRecord(s, "cl_hud", "1", false);
    upsertBindRecord(s, "f", "+fire", "", false);
    upsertLayoutRecord(s, "s", "screen:mainmenu", "mainmenu.scr", false);
    upsertLayoutRecord(s, "s", "gameinfo", "screens.scr:missiondialog", false);
    upsertLayoutRecord(s, "h", "hudweapon", "screens.scr:hudweapon", false);
    upsertLayoutRecord(s, "sm", "dialog:entername", "screens.scr:GetHunterName", false);

    require(isScreenRefUsed(s, "mainmenu.scr"), "isScreenRefUsed true for existing");
    require(!isScreenRefUsed(s, "missing.scr"), "isScreenRefUsed false for missing");
    require(!isScreenRefUsed(s, ""), "isScreenRefUsed false for empty");
    require(countLayoutsForScreenRef(s, "screens.scr:missiondialog") == 1u,
            "countLayoutsForScreenRef matches 1");
    require(countLayoutsForScreenRef(s, "") == 0u,
            "countLayoutsForScreenRef returns 0 for empty");
    require(countLayoutsForMode(s, "s") == 2u, "countLayoutsForMode matches 2 's'");
    require(countLayoutsForMode(s, "sm") == 1u, "countLayoutsForMode matches 1 'sm'");
    require(countLayoutsForMode(s, "") == 0u, "countLayoutsForMode returns 0 for empty");

    require(replaceLayoutScreenRef(s, "screens.scr:missiondialog", "screens.scr:windialog") == 1u,
            "replaceLayoutScreenRef updates matching entry");
    require(getLastLayoutRecord(s, "gameinfo").value().screenRef == "screens.scr:windialog",
            "replaceLayoutScreenRef updated screenRef");
    require(replaceLayoutScreenRef(s, "nonexistent.scr", "other.scr") == 0u,
            "replaceLayoutScreenRef returns 0 when unmatched");

    require(replaceLayoutMode(s, "s", "h") == 2u, "replaceLayoutMode updates 2 's' -> 'h'");
    require(countLayoutsForMode(s, "s") == 0u, "zero 's' after replaceLayoutMode");
    require(countLayoutsForMode(s, "h") == 3u, "three 'h' after replaceLayoutMode");
    require(replaceLayoutMode(s, "z", "h") == 0u, "replaceLayoutMode returns 0 when unmatched");

    // Toggle "h" -> "s" and back "s" -> "h"; "sm" is non-toggleable.
    require(toggleLayoutMode(s, "gameinfo"), "toggleLayoutMode h -> s succeeds");
    require(getLastLayoutRecord(s, "gameinfo").value().mode == "s", "gameinfo toggled to s");
    require(toggleLayoutMode(s, "gameinfo"), "toggleLayoutMode s -> h succeeds");
    require(getLastLayoutRecord(s, "gameinfo").value().mode == "h", "gameinfo toggled back to h");
    require(!toggleLayoutMode(s, "dialog:entername"), "toggleLayoutMode rejects 'sm'");
    require(!toggleLayoutMode(s, "missing_target"), "toggleLayoutMode false for missing target");

    // Ensure set and bind were preserved untouched.
    require(getLastSetValue(s, "cl_hud") == std::optional<std::string>("1"),
            "set record preserved");
    require(getLastBindRecord(s, "f").value().primaryCommand == "+fire",
            "bind record preserved");

    // Validation checks.
    auto expectThrow = [](auto fn, const char* msg) {
        bool threw = false;
        try {
            fn();
        } catch (const std::exception&) {
            threw = true;
        }
        require(threw, msg);
    };
    expectThrow([&]() { replaceLayoutScreenRef(s, "", "a.scr"); },
                "replaceLayoutScreenRef rejects empty oldScreenRef");
    expectThrow([&]() { replaceLayoutScreenRef(s, "a.scr", ""); },
                "replaceLayoutScreenRef rejects empty newScreenRef");
    expectThrow([&]() { replaceLayoutScreenRef(s, "a.scr", "bad ref"); },
                "replaceLayoutScreenRef rejects space in unquoted newScreenRef");
    expectThrow([&]() { replaceLayoutMode(s, "", "s"); },
                "replaceLayoutMode rejects empty oldMode");
    expectThrow([&]() { replaceLayoutMode(s, "s", "bad mode"); },
                "replaceLayoutMode rejects space in newMode");
    expectThrow([&]() { toggleLayoutMode(s, ""); },
                "toggleLayoutMode rejects empty target");

    // 2. GameConfig wrappers.
    GameConfig cfg;
    cfg.setLayout("s", "t1", "a.scr");
    cfg.setLayout("s", "t2", "a.scr");
    require(cfg.isScreenRefUsed("a.scr"), "GameConfig::isScreenRefUsed");
    require(cfg.countLayoutsForScreenRef("a.scr") == 2u,
            "GameConfig::countLayoutsForScreenRef");
    require(cfg.countLayoutsForMode("s") == 2u, "GameConfig::countLayoutsForMode");
    require(cfg.replaceLayoutScreenRef("a.scr", "b.scr") == 2u,
            "GameConfig::replaceLayoutScreenRef");
    require(cfg.replaceLayoutMode("s", "h") == 2u, "GameConfig::replaceLayoutMode");
    require(cfg.toggleLayoutMode("t1"), "GameConfig::toggleLayoutMode");
    require(cfg.layoutForTarget("t1").value().mode == "s", "GameConfig toggled t1 to s");

    // 3. buildLayoutsView modal mode ("sm") label and selection state.
    const ScreenViewModel modalVm = buildLayoutsView({
        {"s", "screen:mainmenu", "mainmenu.scr"},
        {"sm", "dialog:entername", "screens.scr:GetHunterName"},
        {"h", "create_hunter", "screens.scr:confirmdeletehunter"},
        {"x", "custom:panel", "custom.scr"},
    });
    require(modalVm.rows.size() == 4u, "modalVm has 4 rows");
    require(modalVm.rows[1].subtitle == "Show (Modal)" && modalVm.rows[1].selected,
            "sm mode row displays Show (Modal) and is selected");
    require(modalVm.rows[3].subtitle == "Mode: x" && !modalVm.rows[3].selected,
            "unknown mode row displays Mode: x and is not selected");

    // 4. MenuController helpers, dispatchAction shortcuts, and ScreenFlowTrace.
    const auto tmpDir = std::filesystem::temp_directory_path() /
                        "pp_menus_saves_layout_bulk_toggle_test";
    std::filesystem::remove_all(tmpDir);
    SandboxProfileStore store(SandboxRoot::fromPath(tmpDir));
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    require(ctrl.setLayoutDirective("s", "screen:mainmenu", "mainmenu.scr").ok,
            "set mainmenu layout");
    require(ctrl.setLayoutDirective("s", "gameinfo", "screens.scr:missiondialog").ok,
            "set gameinfo layout");
    require(ctrl.setLayoutDirective("sm", "dialog:entername", "screens.scr:GetHunterName").ok,
            "set modal entername layout");

    require(ctrl.isScreenRefUsed("mainmenu.scr"), "ctrl.isScreenRefUsed true");
    require(!ctrl.isScreenRefUsed("   "), "ctrl.isScreenRefUsed false for whitespace");
    require(ctrl.countLayoutsForScreenRef("screens.scr:missiondialog") == 1u,
            "ctrl.countLayoutsForScreenRef == 1");
    require(ctrl.countLayoutsForMode("s") == 2u, "ctrl.countLayoutsForMode('s') == 2");
    require(ctrl.countLayoutsForMode("sm") == 1u, "ctrl.countLayoutsForMode('sm') == 1");

    require(ctrl.dispatchAction("replace_layout_screen",
                                "screens.scr:missiondialog=screens.scr:windialog").ok,
            "dispatchAction replace_layout_screen succeeds");
    require(!ctrl.dispatchAction("replace_layout_screen", "bad_payload").ok,
            "dispatchAction replace_layout_screen rejects missing '='");
    require(!ctrl.dispatchAction("replace_layout_screen", "a.scr= ").ok,
            "dispatchAction replace_layout_screen rejects blank newRef");
    require(ctrl.layoutForTarget("gameinfo").value().screenRef == "screens.scr:windialog",
            "gameinfo screenRef updated via dispatchAction");

    require(ctrl.dispatchAction("replace_layout_mode", "s=h").ok,
            "dispatchAction replace_layout_mode succeeds");
    require(!ctrl.dispatchAction("replace_layout_mode", "no_eq").ok,
            "dispatchAction replace_layout_mode rejects missing '='");
    require(ctrl.countLayoutsForMode("h") == 2u, "two layouts now in mode h");

    require(ctrl.dispatchAction("toggle_layout_mode", "gameinfo").ok,
            "dispatchAction toggle_layout_mode succeeds");
    require(ctrl.layoutForTarget("gameinfo").value().mode == "s",
            "gameinfo toggled back to s via dispatchAction");
    require(!ctrl.dispatchAction("toggle_layout_mode", "dialog:entername").ok,
            "dispatchAction toggle_layout_mode rejects sm mode");
    require(!ctrl.dispatchAction("toggle_layout_mode", "   ").ok,
            "dispatchAction toggle_layout_mode rejects whitespace target");

    bool sawReplaceScreen = false;
    bool sawReplaceMode = false;
    bool sawToggle = false;
    for (const auto& entry : trace.entries()) {
        if (entry.actionId == "replace_layout_screen" && entry.ok) {
            sawReplaceScreen = true;
        } else if (entry.actionId == "replace_layout_mode" && entry.ok) {
            sawReplaceMode = true;
        } else if (entry.actionId == "toggle_layout_mode" && entry.ok) {
            sawToggle = true;
        }
    }
    require(sawReplaceScreen && sawReplaceMode && sawToggle,
            "trace recorded replace_layout_screen, replace_layout_mode, and toggle_layout_mode");
    std::filesystem::remove_all(tmpDir);
}

void testAuthenticLayoutsCatalogAndControllerActions() {
    using namespace pp;
    using namespace pp::profile;
    using namespace pp::ui;

    // 1. Authentic layout catalog lookups and helpers
    require(kAuthenticLayouts.size() == 14u, "kAuthenticLayouts has 14 authentic directives");
    require(isAuthenticLayoutMode("s"), "'s' is an authentic layout mode");
    require(isAuthenticLayoutMode("sm"), "'sm' is an authentic layout mode");
    require(isAuthenticLayoutMode("h"), "'h' is an authentic layout mode");
    require(!isAuthenticLayoutMode("x"), "'x' is not an authentic layout mode");
    require(isAuthenticLayoutMode("  s\t"), "isAuthenticLayoutMode trims ASCII whitespace");
    require(isAuthenticLayoutMode("\rsm "), "isAuthenticLayoutMode trims modal mode");
    require(!isAuthenticLayoutMode("   "), "isAuthenticLayoutMode rejects whitespace-only mode");

    require(formatLayoutModeLabel("s") == "Show", "formatLayoutModeLabel('s')");
    require(formatLayoutModeLabel("sm") == "Show (Modal)", "formatLayoutModeLabel('sm')");
    require(formatLayoutModeLabel("h") == "Hide", "formatLayoutModeLabel('h')");
    require(formatLayoutModeLabel("  h\t") == "Hide", "formatLayoutModeLabel trims ASCII whitespace");
    require(formatLayoutModeLabel("custom") == "Mode: custom", "formatLayoutModeLabel('custom')");
    require(formatLayoutModeLabel("  custom ") == "Mode: custom",
            "formatLayoutModeLabel trims custom mode");

    const auto* mainEntry = findAuthenticLayout("screen:mainmenu");
    require(mainEntry != nullptr && mainEntry->mode == "s" &&
                mainEntry->screenRef == "mainmenu.scr" && mainEntry->label == "Main Menu",
            "findAuthenticLayout finds screen:mainmenu");
    require(findAuthenticLayout("  screen:mainmenu\t") == mainEntry,
            "findAuthenticLayout trims ASCII whitespace");
    require(findAuthenticLayout("   ") == nullptr,
            "findAuthenticLayout returns nullptr for whitespace-only target");
    const auto* modalEntry = findAuthenticLayout("dialog:entername");
    require(modalEntry != nullptr && modalEntry->mode == "sm" &&
                modalEntry->screenRef == "screens.scr:GetHunterName",
            "findAuthenticLayout finds dialog:entername modal");
    require(findAuthenticLayout("nonexistent:target") == nullptr,
            "findAuthenticLayout returns nullptr for unknown target");
    require(isAuthenticLayoutTarget("screen:credit_screen"),
            "isAuthenticLayoutTarget returns true for screen:credit_screen");
    require(isAuthenticLayoutTarget("  screen:credit_screen "),
            "isAuthenticLayoutTarget trims ASCII whitespace");
    require(!isAuthenticLayoutTarget("unknown"),
            "isAuthenticLayoutTarget returns false for unknown target");

    const auto* byRef = findAuthenticLayoutByScreenRef("screens.scr:dinopedia");
    require(byRef != nullptr && byRef->target == "screen:dinopedia_screen" &&
                byRef->label == "Dinopedia",
            "findAuthenticLayoutByScreenRef finds dinopedia");
    require(findAuthenticLayoutByScreenRef("  screens.scr:dinopedia\n") == byRef,
            "findAuthenticLayoutByScreenRef trims ASCII whitespace");
    require(findAuthenticLayoutByScreenRef("   ") == nullptr,
            "findAuthenticLayoutByScreenRef returns nullptr for whitespace-only ref");
    require(findAuthenticLayoutByScreenRef("screens.scr:doesnotexist") == nullptr,
            "findAuthenticLayoutByScreenRef returns nullptr for unknown ref");

    // 2. buildLayoutsView enrichment (counts, tooltips, seed_layouts action)
    {
        const auto vmEmpty = buildLayoutsView({});
        bool hasSeedAction = false;
        for (const auto& a : vmEmpty.actions) {
            if (a.id == "seed_layouts" && a.enabled) {
                hasSeedAction = true;
            }
        }
        require(hasSeedAction, "buildLayoutsView offers seed_layouts even when empty");
        require(vmEmpty.summaryLines.size() == 1u,
                "buildLayoutsView omits Shown/Hidden line when empty");

        const auto vmPopulated = buildLayoutsView({
            {"s", "screen:mainmenu", "mainmenu.scr"},
            {"sm", "dialog:entername", "screens.scr:GetHunterName"},
            {"h", "create_hunter", "screens.scr:confirmdeletehunter"},
            {"s", "custom:panel", "screens.scr:dinopedia"},
        });
        require(vmPopulated.rows.size() == 4u, "buildLayoutsView populated row count");
        require(vmPopulated.summaryLines.size() >= 2u &&
                    vmPopulated.summaryLines[1] == "Shown: 3, Hidden: 1",
                "buildLayoutsView counts s+sm as Shown and h as Hidden");
        require(vmPopulated.rows[0].tooltip == "Main Menu",
                "buildLayoutsView populates tooltip from authentic target");
        require(vmPopulated.rows[1].subtitle == "Show (Modal)" &&
                    vmPopulated.rows[1].selected,
                "buildLayoutsView marks modal row as Show (Modal) and selected");
        require(vmPopulated.rows[2].subtitle == "Hide" && !vmPopulated.rows[2].selected,
                "buildLayoutsView marks hidden row as Hide and unselected");
        require(vmPopulated.rows[3].tooltip == "Dinopedia",
                "buildLayoutsView falls back to screenRef lookup for authentic tooltip");

        const auto vmSkippedBlank = buildLayoutsView({
            {"s", "   ", "mainmenu.scr"},
            {"s", "screen:mainmenu", "mainmenu.scr"},
        });
        require(vmSkippedBlank.rows.size() == 1u &&
                    !vmSkippedBlank.summaryLines.empty() &&
                    vmSkippedBlank.summaryLines[0] == "Active layout directives: 1",
                "buildLayoutsView counts non-blank rows in Active layout directives summary");
    }

    // 3. MenuController seedAuthenticLayouts / restoreAuthenticLayout / dispatchAction
    const auto tmpDir =
        std::filesystem::temp_directory_path() / "pp_menus_saves_authentic_layouts_test";
    std::filesystem::remove_all(tmpDir);
    std::filesystem::create_directories(tmpDir);
    const SandboxRoot root = SandboxRoot::fromPath(tmpDir);
    SandboxProfileStore store(root);

    // Seed a cvar and bind to verify layout operations preserve them.
    GameConfig initial;
    initial.setLastHunter("PresetTester");
    initial.setBind("space", "+jump", "");
    store.saveConfig(initial);

    CareerCatalog catalog;
    MenuController controller(store, catalog);
    ScreenFlowTrace trace;
    controller.setFlowTrace(&trace);

    require(controller.dispatchAction("seed_layouts").ok,
            "dispatchAction seed_layouts succeeds on MainMenu");
    require(controller.layoutCount() == kAuthenticLayouts.size(),
            "seed_layouts writes all authentic layout directives");
    const auto seededVm = controller.buildLayoutsViewModel();
    require(seededVm.rows.size() == kAuthenticLayouts.size(),
            "buildLayoutsViewModel surfaces all seeded authentic layouts");

    // Mutate screen:mainmenu and restore it via dispatchAction restore_layout.
    require(controller.setLayoutDirective("h", "screen:mainmenu", "custom.scr").ok,
            "override screen:mainmenu before restore");
    require(controller.layoutForTarget("screen:mainmenu")->mode == "h",
            "override took effect");
    require(controller.dispatchAction("restore_layout", "screen:mainmenu").ok,
            "dispatchAction restore_layout restores screen:mainmenu");
    const auto restored = controller.layoutForTarget("screen:mainmenu");
    require(restored.has_value() && restored->mode == "s" &&
                restored->screenRef == "mainmenu.scr",
            "restore_layout restores authentic mode and screenRef");

    // Error paths
    require(!controller.restoreAuthenticLayout("").ok,
            "restoreAuthenticLayout rejects empty target");
    require(!controller.restoreAuthenticLayout("not:authentic").ok,
            "restoreAuthenticLayout rejects unknown target");

    // Verify set and bind records were preserved.
    const GameConfig after = store.loadConfig();
    require(after.lastHunter() == "PresetTester", "layout seed/restore preserves set cvars");
    require(after.bindForKey("space").has_value() &&
                after.bindForKey("space")->primaryCommand == "+jump",
            "layout seed/restore preserves bind records");

    // Verify ScreenFlowTrace recorded seed_layouts and restore_layout.
    bool sawSeed = false;
    bool sawRestore = false;
    for (const auto& entry : trace.entries()) {
        if (entry.actionId == "seed_layouts" && entry.ok) {
            sawSeed = true;
        } else if (entry.actionId == "restore_layout" && entry.ok &&
                   entry.payload == "screen:mainmenu") {
            sawRestore = true;
        }
    }
    require(sawSeed && sawRestore,
            "trace recorded seed_layouts and restore_layout");
    std::filesystem::remove_all(tmpDir);
}

static void testSetRecordHelpersAndVerifiedCvarCatalog() {
    using pp::require;
    using namespace pp::profile;
    using namespace pp::ui;

    // 1. Catalog lookup helpers.
    require(kVerifiedCvars.size() == 22u, "kVerifiedCvars has 22 verified cvars");
    require(isVerifiedCvar("cl_fov") && isVerifiedCvar("last_hunter") &&
                isVerifiedCvar("snd_3denabled") && isVerifiedCvar("cfg_sysprofile"),
            "verified cvars recognized");
    require(!isVerifiedCvar("not_a_real_cvar") && !isVerifiedCvar(""),
            "unknown/empty cvars rejected");
    const auto* fovEntry = findVerifiedCvar("cl_fov");
    require(fovEntry != nullptr && fovEntry->kind == CvarKind::Int &&
                fovEntry->label == "Field of View",
            "findVerifiedCvar returns metadata for cl_fov");
    require(cvarKindName(CvarKind::Bool) == "Bool" &&
                cvarKindName(CvarKind::Int) == "Int" &&
                cvarKindName(CvarKind::String) == "String",
            "cvarKindName labels match");

    // 2. SaveScript & GameConfig set record helpers (last-wins dedup + remove).
    pp::SaveScript script;
    upsertSetRecord(script, "last_hunter", "OldHunter", true);
    upsertSetInt(script, "cl_fov", 75, false);
    upsertSetRecord(script, "custom_cvar", "alpha", true);
    upsertBindRecord(script, "space", "+jump", {}, true);
    upsertLayoutRecord(script, "s", "screen:mainmenu", "mainmenu.scr", false);

    // Append duplicate `set` entry directly to verify last-wins deduplication.
    pp::ScriptEntry dup;
    dup.kind = pp::ScriptKind::set;
    dup.line = script.entries.size() + 1u;
    dup.command = "set";
    dup.args.push_back({"cl_fov", false});
    dup.args.push_back({"90", false});
    dup.setInt = 90;
    script.entries.push_back(dup);

    const auto listed = listSetRecords(script);
    require(listed.size() == 3u, "listSetRecords deduplicates by key");
    require(countSetRecords(script) == 3u, "countSetRecords matches unique keys");
    require(hasSetKey(script, "cl_fov") && !hasSetKey(script, "missing_key"),
            "hasSetKey reflects active keys");
    auto fovIt = std::find_if(listed.begin(), listed.end(),
                              [](const pp::SetRecord& r) { return r.key == "cl_fov"; });
    require(fovIt != listed.end() && fovIt->value.text == "90" && fovIt->setInt == 90,
            "listSetRecords keeps last-wins value for duplicate key");

    require(!removeSetRecord(script, ""), "removeSetRecord rejects empty key");
    require(!removeSetRecord(script, "nonexistent"), "removeSetRecord returns false when absent");
    require(removeSetRecord(script, "cl_fov"), "removeSetRecord removes all duplicates of cl_fov");
    require(!hasSetKey(script, "cl_fov") && countSetRecords(script) == 2u,
            "removeSetRecord removed cl_fov cleanly");
    require(hasBindKey(script, "space") && hasLayoutTarget(script, "screen:mainmenu"),
            "removeSetRecord preserves bind and layout entries");

    // GameConfig wrapper methods.
    GameConfig cfg;
    cfg.script = script;
    require(cfg.settingCount() == 2u && cfg.hasSettingKey("custom_cvar") &&
                cfg.settings().size() == 2u,
            "GameConfig set query methods match SaveScript");
    require(cfg.removeSetting("custom_cvar") && !cfg.hasSettingKey("custom_cvar") &&
                cfg.settingCount() == 1u,
            "GameConfig::removeSetting works");

    // 3. buildCvarsView enrichment & summary counts.
    const std::vector<ActiveCvarSetting> viewInputs{
        {"cl_hud", "1"},
        {"custom_flag", "yes"},
        {"   ", "ignored"},
    };
    const ScreenViewModel vm = buildCvarsView(viewInputs);
    require(vm.screenKey == "cvars" && vm.rows.size() == 2u,
            "buildCvarsView skips whitespace keys");
    require(vm.rows[0].badge == "Bool" && vm.rows[0].tooltip == "HUD Enabled" &&
                vm.rows[0].selected,
            "buildCvarsView enriches verified cvar row");
    require(vm.rows[1].badge == "Custom" && !vm.rows[1].selected,
            "buildCvarsView marks custom cvar row");
    require(vm.summaryLines.size() == 2u &&
                vm.summaryLines[0] == "Active cvars: 2" &&
                vm.summaryLines[1] == "Verified: 1, Custom: 1",
            "buildCvarsView summary counts match");
    require(vm.findAction("reset_settings") != nullptr &&
                vm.findAction("back") != nullptr,
            "buildCvarsView exposes reset_settings and back actions");

    // 4. MenuController helpers & dispatchAction("remove_setting").
    const auto tmpDir =
        std::filesystem::temp_directory_path() / "pp_menus_saves_cvars_test";
    std::filesystem::remove_all(tmpDir);
    std::filesystem::create_directories(tmpDir);
    SandboxProfileStore store(SandboxRoot::fromPath(tmpDir));
    GameConfig seed;
    seed.setLastHunter("CvarTester");
    seed.setFov(80);
    upsertSetRecord(seed.script, "custom_x", "42", false);
    seed.setBind("space", "+jump");
    seed.setLayout("s", "screen:mainmenu", "mainmenu.scr", false);
    store.saveConfig(seed);

    CareerCatalog catalog;
    ScreenFlowTrace trace;
    MenuController ctrl(store, catalog);
    ctrl.setFlowTrace(&trace);

    require(ctrl.settingCount() == 3u && ctrl.hasSettingKey("cl_fov") &&
                !ctrl.hasSettingKey("   "),
            "MenuController settingCount/hasSettingKey match config.cfg");
    const auto cvm = ctrl.buildCvarsViewModel();
    require(cvm.rows.size() == 3u, "MenuController::buildCvarsViewModel returns active cvars");

    require(!ctrl.removeSetting("   ").ok, "removeSetting rejects whitespace key");
    require(!ctrl.removeSetting("missing_cvar").ok, "removeSetting fails for missing key");
    require(ctrl.dispatchAction("remove_setting", "custom_x").ok,
            "dispatchAction(remove_setting) removes custom_x");
    require(!ctrl.hasSettingKey("custom_x") && ctrl.settingCount() == 2u,
            "custom_x removed from sandbox config.cfg");
    require(ctrl.removeSetting("cl_fov").ok && !ctrl.hasSettingKey("cl_fov"),
            "removeSetting removes cl_fov");

    const GameConfig after = store.loadConfig();
    require(after.lastHunter() == "CvarTester" &&
                after.bindForKey("space").has_value() &&
                after.hasLayoutTarget("screen:mainmenu"),
            "removeSetting preserves other set, bind, and layout records");

    bool sawRemove = false;
    for (const auto& entry : trace.entries()) {
        if (entry.actionId == "remove_setting" && entry.ok &&
            entry.payload == "custom_x") {
            sawRemove = true;
        }
    }
    require(sawRemove, "trace recorded remove_setting action");
    std::filesystem::remove_all(tmpDir);
}

void testSetBulkOpsPrefixQueriesAndCvarsFilter() {
    using namespace pp;
    using namespace pp::profile;
    using namespace pp::ui;

    // 1) SaveScript set bulk/copy/prefix helpers preserve bind and layout records.
    pp::SaveScript script;
    upsertSetRecord(script, "cl_hud", "1", false);
    upsertSetInt(script, "cl_fov", 85, false);
    upsertSetInt(script, "cl_fov", 90, false); // duplicate last-wins
    upsertSetRecord(script, "snd_music", "0", false);
    upsertSetRecord(script, "custom_foo", "bar", true);
    upsertBindRecord(script, "space", "+jump");
    upsertLayoutRecord(script, "s", "screen:mainmenu", "mainmenu.scr", false);

    const auto clKeys = findSetKeysWithPrefix(script, "cl_");
    require(clKeys.size() == 2u && countSetKeysWithPrefix(script, "cl_") == 2u,
            "findSetKeysWithPrefix/countSetKeysWithPrefix deduplicate cl_ keys");
    require(findSetKeysWithPrefix(script, "").size() == 4u,
            "empty prefix returns all unique active set keys");
    require(copySetRecord(script, "cl_fov", "cl_fov_backup"),
            "copySetRecord copies active int set record");
    require(getLastSetInt(script, "cl_fov_backup") == 90,
            "copySetRecord preserves last-wins parsed integer");
    require(copySetRecord(script, "cl_fov", "cl_fov"),
            "copySetRecord self-copy returns true");
    require(!copySetRecord(script, "missing_key", "dst_key"),
            "copySetRecord returns false when source missing");
    require(removeSetKeysWithPrefix(script, "") == 0u,
            "removeSetKeysWithPrefix empty prefix is a no-op");
    require(removeSetKeysWithPrefix(script, "cl_") == 3u,
            "removeSetKeysWithPrefix removes all cl_ entries including backup");
    require(!hasSetKey(script, "cl_fov") && hasSetKey(script, "snd_music") &&
                hasSetKey(script, "custom_foo"),
            "removeSetKeysWithPrefix preserves non-matching set records");
    require(removeAllSetRecords(script) == 2u,
            "removeAllSetRecords removes remaining set records");
    require(countSetRecords(script) == 0u && hasBindKey(script, "space") &&
                hasLayoutTarget(script, "screen:mainmenu"),
            "removeAllSetRecords preserves bind and layout records");

    // Invalid key validation in copySetRecord.
    bool threwBadCopy = false;
    try {
        (void)copySetRecord(script, "bad key", "dst");
    } catch (const std::exception&) {
        threwBadCopy = true;
    }
    require(threwBadCopy, "copySetRecord rejects whitespace in key");

    // 2) GameConfig wrappers.
    GameConfig cfg;
    upsertSetRecord(cfg.script, "snd_3denabled", "1", false);
    upsertSetRecord(cfg.script, "snd_music", "0", false);
    upsertSetRecord(cfg.script, "cl_hud", "1", false);
    require(cfg.copySetting("cl_hud", "cl_hud_bak"), "GameConfig::copySetting works");
    require(cfg.countSettingsWithPrefix("snd_") == 2u &&
                cfg.settingKeysWithPrefix("snd_").size() == 2u,
            "GameConfig prefix queries work");
    require(cfg.removeSettingsWithPrefix("snd_") == 2u &&
                cfg.settingCount() == 2u,
            "GameConfig::removeSettingsWithPrefix works");
    require(cfg.clearSettings() == 2u && cfg.settingCount() == 0u,
            "GameConfig::clearSettings works");

    // 3) Verified cvar catalog prefix/kind queries & filtered buildCvarsView.
    require(!findVerifiedCvarsByPrefix("snd_").empty(),
            "findVerifiedCvarsByPrefix finds snd_ cvars");
    require(findVerifiedCvarsByPrefix("  snd_\t").size() ==
                findVerifiedCvarsByPrefix("snd_").size(),
            "findVerifiedCvarsByPrefix trims ASCII whitespace");
    require(findVerifiedCvarsByPrefix("").size() == kVerifiedCvars.size(),
            "empty prefix returns all verified cvars");
    require(findVerifiedCvarsByPrefix("   ").size() == kVerifiedCvars.size(),
            "whitespace-only prefix returns all verified cvars");
    require(findVerifiedCvar("  cl_fov\t") != nullptr &&
                findVerifiedCvar("  cl_fov\t")->key == "cl_fov",
            "findVerifiedCvar trims ASCII whitespace");
    require(findVerifiedCvar("   ") == nullptr,
            "findVerifiedCvar returns nullptr for whitespace-only key");
    require(isVerifiedCvar("  cl_hud "),
            "isVerifiedCvar trims ASCII whitespace");
    require(countVerifiedCvarsByKind(CvarKind::Int) ==
                findVerifiedCvarsByKind(CvarKind::Int).size() &&
                countVerifiedCvarsByKind(CvarKind::Bool) > 0u &&
                countVerifiedCvarsByKind(CvarKind::String) == 2u,
            "verified cvar kind helpers agree");

    const std::vector<ActiveCvarSetting> active{
        {"cl_fov", "85"},
        {"cl_hud", "1"},
        {"snd_music", "0"},
        {"custom_alpha", "hi"},
    };
    const auto filtered = buildCvarsView(active, "cl_");
    require(filtered.rows.size() == 2u && filtered.summaryLines.size() == 3u &&
                filtered.summaryLines[0] == "Active cvars: 4" &&
                filtered.summaryLines[1] == "Showing: 2 (prefix: cl_)",
            "buildCvarsView filters by prefix and emits total/showing summary");
    const auto unfiltered = buildCvarsView(active, "   ");
    require(unfiltered.rows.size() == 4u && unfiltered.summaryLines.size() == 2u,
            "buildCvarsView treats whitespace-only prefix as unfiltered");

    // 4) MenuController helpers and dispatchAction shortcuts.
    const std::filesystem::path tmpDir =
        std::filesystem::temp_directory_path() / "pp_menus_saves_cvars_bulk_test";
    std::filesystem::remove_all(tmpDir);
    std::filesystem::create_directories(tmpDir);
    SandboxProfileStore store(SandboxRoot::fromPath(tmpDir));
    GameConfig seed;
    seed.setBind("w", "+forward");
    seed.setLayout("s", "screen:mainmenu", "mainmenu.scr", false);
    store.saveConfig(seed);

    CareerCatalog catalog;
    ScreenFlowTrace trace;
    MenuController ctrl(store, catalog);
    ctrl.setFlowTrace(&trace);

    require(!ctrl.dispatchAction("set_setting", "no_equals").ok,
            "dispatchAction(set_setting) rejects missing '='");
    require(!ctrl.dispatchAction("set_setting", "   =val").ok,
            "dispatchAction(set_setting) rejects blank key");
    require(ctrl.dispatchAction("set_setting", "custom_a=hello").ok &&
                ctrl.dispatchAction("set_setting", "cl_fov=88").ok &&
                ctrl.dispatchAction("set_setting", "cl_hud=1").ok,
            "dispatchAction(set_setting) persists settings");
    require(!ctrl.dispatchAction("copy_setting", "bad_payload").ok,
            "dispatchAction(copy_setting) rejects missing '->'");
    require(ctrl.dispatchAction("copy_setting", "custom_a->custom_b").ok,
            "dispatchAction(copy_setting) copies setting");
    require(ctrl.settingKeysWithPrefix("cl_").size() == 2u,
            "MenuController::settingKeysWithPrefix returns cl_ keys");
    const auto cvmCl = ctrl.buildCvarsViewModel("cl_");
    require(cvmCl.rows.size() == 2u,
            "MenuController::buildCvarsViewModel filters by prefix");
    require(!ctrl.removeSettingsWithPrefix("   ").ok &&
                !ctrl.removeSettingsWithPrefix("zzz_").ok,
            "removeSettingsWithPrefix rejects blank and unmatched prefixes");
    require(ctrl.dispatchAction("remove_settings_prefix", "cl_").ok &&
                ctrl.settingKeysWithPrefix("cl_").empty(),
            "dispatchAction(remove_settings_prefix) removes cl_ settings");
    require(ctrl.dispatchAction("clear_settings").ok && ctrl.settingCount() == 0u,
            "dispatchAction(clear_settings) removes remaining settings");
    require(ctrl.dispatchAction("clear_settings").ok,
            "clear_settings succeeds as no-op when already empty");

    const GameConfig after = store.loadConfig();
    require(after.bindForKey("w").has_value() &&
                after.hasLayoutTarget("screen:mainmenu"),
            "clear_settings preserves bind and layout records");
    std::filesystem::remove_all(tmpDir);
}

void testSetRenameSwapToggleReplaceAndCvarsScope() {
    using namespace pp::profile;
    using namespace pp::ui;

    // 1) SaveScript rename / swap / toggle / replace helpers preserving bind/layout.
    pp::SaveScript script;
    upsertSetInt(script, "cl_fov", 85, false);
    upsertSetRecord(script, "custom_tag", "alpha", true);
    upsertSetRecord(script, "custom_other", "alpha", true);
    upsertSetInt(script, "cl_hud", 1, false);
    upsertBindRecord(script, "w", "+forward", "", true);
    upsertLayoutRecord(script, "s", "screen:mainmenu", "mainmenu.scr", false);

    pp::require(!renameSetRecord(script, "missing_key", "dest_key"),
                "renameSetRecord returns false when source missing");
    pp::require(renameSetRecord(script, "cl_fov", "cl_fov"),
                "renameSetRecord self-rename is no-op returning true");
    pp::require(renameSetRecord(script, "cl_fov", "custom_fov") &&
                    !hasSetKey(script, "cl_fov") &&
                    getLastSetInt(script, "custom_fov") == 85,
                "renameSetRecord moves last-wins entry and preserves setInt");
    expectThrow([&] { (void)renameSetRecord(script, "bad key", "ok"); },
                "renameSetRecord rejects whitespace in key");

    pp::require(!swapSetRecords(script, "nope_a", "nope_b"),
                "swapSetRecords returns false when neither key exists");
    pp::require(swapSetRecords(script, "custom_fov", "custom_tag") &&
                    getLastSetValue(script, "custom_fov") == "alpha" &&
                    getLastSetInt(script, "custom_tag") == 85,
                "swapSetRecords swaps values and setInt between existing keys");
    pp::require(swapSetRecords(script, "custom_tag", "only_dest") &&
                    !hasSetKey(script, "custom_tag") &&
                    getLastSetInt(script, "only_dest") == 85,
                "swapSetRecords moves single existing key to missing peer");

    pp::require(!toggleSetBool(script, "cl_hud") && getLastSetInt(script, "cl_hud") == 0,
                "toggleSetBool toggles 1 -> 0");
    pp::require(toggleSetBool(script, "cl_hud") && getLastSetInt(script, "cl_hud") == 1,
                "toggleSetBool toggles 0 -> 1");
    pp::require(toggleSetBool(script, "cl_new_flag") && getLastSetInt(script, "cl_new_flag") == 1,
                "toggleSetBool initializes absent key to 1");

    pp::require(replaceSetValue(script, "alpha", "beta") == 2u &&
                    getLastSetValue(script, "custom_fov") == "beta" &&
                    getLastSetValue(script, "custom_other") == "beta",
                "replaceSetValue replaces all matching value occurrences");
    pp::require(replaceSetValue(script, "beta", "beta") == 0u,
                "replaceSetValue returns 0 for identical old/new value");
    pp::require(replaceSetValue(script, "nonexistent", "gamma") == 0u,
                "replaceSetValue returns 0 when no entry matches");
    expectThrow([&] { (void)replaceSetValue(script, "beta", "bad\nval"); },
                "replaceSetValue rejects newline in replacement");
    expectThrow([&] { (void)replaceSetValue(script, "beta", "bad\"val"); },
                "replaceSetValue rejects quote for quoted entry");
    pp::require(replaceSetValue(script, "beta", "42") == 2u &&
                    getLastSetInt(script, "custom_fov") == 42,
                "replaceSetValue updates setInt when newValue parses as integer");

    // 2) GameConfig wrappers + CvarFilterScope view model.
    GameConfig cfg;
    cfg.script = script;
    pp::require(cfg.renameSetting("only_dest", "cl_fov") && cfg.fov() == 85,
                "GameConfig::renameSetting moves key back to cl_fov");
    pp::require(cfg.toggleSettingBool("snd_music") && cfg.soundMusicEnabled() == 1,
                "GameConfig::toggleSettingBool sets absent snd_music to 1");
    pp::require(cfg.swapSettings("custom_fov", "custom_other"),
                "GameConfig::swapSettings swaps two custom keys");
    pp::require(cfg.replaceSettingValue("42", "99") == 2u,
                "GameConfig::replaceSettingValue updates matching values");

    std::vector<ActiveCvarSetting> active;
    for (const auto& r : cfg.settings()) {
        active.push_back({r.key, r.value.text});
    }
    const auto vmVerified = buildCvarsView(active, {}, CvarFilterScope::VerifiedOnly);
    const auto vmCustom = buildCvarsView(active, {}, CvarFilterScope::CustomOnly);
    const auto vmCustomPrefix = buildCvarsView(active, "custom_", CvarFilterScope::CustomOnly);
    pp::require(vmVerified.findRow("cl_fov") != nullptr &&
                    vmVerified.findRow("custom_fov") == nullptr &&
                    !vmVerified.summaryLines.empty(),
                "buildCvarsView(VerifiedOnly) filters to verified cvars only");
    pp::require(vmCustom.findRow("custom_fov") != nullptr &&
                    vmCustom.findRow("cl_fov") == nullptr,
                "buildCvarsView(CustomOnly) filters to custom cvars only");
    pp::require(vmCustomPrefix.rows.size() == 2u,
                "buildCvarsView(prefix, CustomOnly) intersects prefix and scope");
    pp::require(cvarFilterScopeName(CvarFilterScope::VerifiedOnly) == "Verified only" &&
                    cvarFilterScopeName(CvarFilterScope::CustomOnly) == "Custom only",
                "cvarFilterScopeName returns expected labels");

    // 3) MenuController helpers + dispatchAction shortcuts.
    const std::filesystem::path tmpDir =
        std::filesystem::temp_directory_path() / "pp_ms_set_rename_swap_toggle_replace";
    std::filesystem::remove_all(tmpDir);
    std::filesystem::create_directories(tmpDir);
    SandboxProfileStore store(SandboxRoot::fromPath(tmpDir));
    store.saveConfig(cfg);

    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    pp::require(ctrl.buildCvarsViewModel({}, CvarFilterScope::VerifiedOnly).findRow("cl_fov") != nullptr &&
                    ctrl.buildCvarsViewModel({}, CvarFilterScope::CustomOnly).findRow("cl_fov") == nullptr,
                "MenuController::buildCvarsViewModel forwards CvarFilterScope");

    pp::require(!ctrl.dispatchAction("rename_setting", "badpayload").ok,
                "dispatchAction(rename_setting) rejects missing '='");
    pp::require(ctrl.dispatchAction("rename_setting", "custom_fov=custom_renamed").ok &&
                    store.loadConfig().hasSettingKey("custom_renamed"),
                "dispatchAction(rename_setting) renames setting");
    pp::require(!ctrl.dispatchAction("swap_settings", "badpayload").ok,
                "dispatchAction(swap_settings) rejects missing '='");
    pp::require(ctrl.dispatchAction("swap_settings", "custom_renamed=cl_fov").ok &&
                    store.loadConfig().fov() == 99,
                "dispatchAction(swap_settings) swaps settings");
    pp::require(!ctrl.dispatchAction("toggle_setting", "   ").ok,
                "dispatchAction(toggle_setting) rejects blank key");
    pp::require(ctrl.dispatchAction("toggle_setting", "snd_music").ok &&
                    store.loadConfig().soundMusicEnabled() == 0,
                "dispatchAction(toggle_setting) toggles bool cvar");
    pp::require(!ctrl.dispatchAction("replace_setting_value", "badpayload").ok,
                "dispatchAction(replace_setting_value) rejects missing '='");
    pp::require(ctrl.dispatchAction("replace_setting_value", "99=101").ok &&
                    store.loadConfig().fov() == 101,
                "dispatchAction(replace_setting_value) updates matching values");

    const GameConfig finalCfg = store.loadConfig();
    pp::require(finalCfg.bindForKey("w").has_value() &&
                    finalCfg.hasLayoutTarget("screen:mainmenu"),
                "set helpers preserve bind and layout records");
    std::filesystem::remove_all(tmpDir);
}

void testSetDiffMergeKindFilterAndResetSetting() {
    using pp::profile::GameConfig;
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::ActiveCvarSetting;
    using pp::ui::buildCvarsDiffView;
    using pp::ui::buildCvarsView;
    using pp::ui::CareerCatalog;
    using pp::ui::CvarDiffEntry;
    using pp::ui::CvarFilterScope;
    using pp::ui::CvarKind;
    using pp::ui::MenuController;
    using pp::ui::SettingsSnapshot;

    // 1) SaveScript diffSetRecords / mergeSetRecords
    GameConfig base;
    base.setFov(75);
    base.setHudEnabled(true);
    pp::profile::upsertSetRecord(base.script, "custom_a", "old", true);
    base.setBind("w", "+forward", "");
    base.setLayout("s", "screen:mainmenu", "mainmenu.scr");

    GameConfig other;
    other.setFov(90);                      // changed
    other.setHudEnabled(true);             // unchanged
    pp::profile::upsertSetRecord(other.script, "custom_b", "added", true); // added
    // custom_a removed in other

    const auto diffs = base.diffSettings(other);
    pp::require(diffs.size() == 3u, "diffSettings returns 3 sorted diffs");
    pp::require(diffs[0].key == "cl_fov" && diffs[0].baseValue == "75" &&
                    diffs[0].otherValue == "90",
                "diffSettings detects changed cl_fov");
    pp::require(diffs[1].key == "custom_a" && diffs[1].baseValue == "old" &&
                    !diffs[1].otherValue.has_value(),
                "diffSettings detects removed custom_a");
    pp::require(diffs[2].key == "custom_b" && !diffs[2].baseValue.has_value() &&
                    diffs[2].otherValue == "added",
                "diffSettings detects added custom_b");

    // mergeSettings with overwriteExisting = false keeps cl_fov = 75
    GameConfig mergedNoOverwrite = base;
    pp::require(mergedNoOverwrite.mergeSettings(other, false) == 1u,
                "mergeSettings(false) only inserts missing key");
    pp::require(mergedNoOverwrite.fov() == 75 &&
                    pp::profile::getLastSetValue(mergedNoOverwrite.script, "custom_b") == "added",
                "mergeSettings(false) preserves existing cl_fov and adds custom_b");

    // mergeSettings with overwriteExisting = true updates cl_fov to 90 and preserves bind/layout
    GameConfig mergedOverwrite = base;
    pp::require(mergedOverwrite.mergeSettings(other, true) == 2u,
                "mergeSettings(true) inserts missing key and updates changed key");
    pp::require(mergedOverwrite.fov() == 90 &&
                    pp::profile::getLastSetInt(mergedOverwrite.script, "cl_fov") == 90 &&
                    mergedOverwrite.bindForKey("w").has_value() &&
                    mergedOverwrite.hasLayoutTarget("screen:mainmenu"),
                "mergeSettings(true) preserves setInt, bind, and layout");

    // 2) buildCvarsView with CvarKind filter and buildCvarsDiffView
    const std::vector<ActiveCvarSetting> active{
        {"cl_fov", "90"},
        {"cl_hud", "1"},
        {"last_hunter", "Rex"},
        {"my_custom", "abc"},
    };
    const auto boolVm = buildCvarsView(active, {}, CvarFilterScope::All, CvarKind::Bool);
    pp::require(boolVm.rows.size() == 1u && boolVm.rows[0].id == "cl_hud",
                "buildCvarsView(CvarKind::Bool) filters to Bool cvars only");
    bool sawKindLine = false;
    for (const auto& line : boolVm.summaryLines) {
        if (line == "Kind: Bool") {
            sawKindLine = true;
        }
    }
    pp::require(sawKindLine, "buildCvarsView emits Kind summary line");

    const auto intVm = buildCvarsView(active, {}, CvarFilterScope::All, CvarKind::Int);
    pp::require(intVm.rows.size() == 1u && intVm.rows[0].id == "cl_fov",
                "buildCvarsView(CvarKind::Int) filters to Int cvars only");

    const auto strVm = buildCvarsView(active, {}, CvarFilterScope::All, CvarKind::String);
    pp::require(strVm.rows.size() == 1u && strVm.rows[0].id == "last_hunter",
                "buildCvarsView(CvarKind::String) filters to String cvars only");

    const auto diffVm = buildCvarsDiffView(
        std::vector<CvarDiffEntry>{
            {"cl_fov", "75", "90"},
            {"custom_a", "old", std::nullopt},
            {"custom_b", std::nullopt, "added"},
        },
        "Test Diff");
    pp::require(diffVm.screenKey == "cvars_diff" && diffVm.title == "Test Diff" &&
                    diffVm.rows.size() == 3u,
                "buildCvarsDiffView builds 3 rows");
    pp::require(diffVm.findRow("cl_fov")->badge == "Changed" &&
                    diffVm.findRow("custom_a")->badge == "Removed" &&
                    diffVm.findRow("custom_b")->badge == "Added",
                "buildCvarsDiffView badges match diff types");

    // 3) MenuController diff/reset_setting helpers and dispatchAction
    const std::filesystem::path tmpDir =
        std::filesystem::temp_directory_path() / "pp_menus_saves_diff_reset";
    std::filesystem::remove_all(tmpDir);
    std::filesystem::create_directories(tmpDir);
    const SandboxRoot root = SandboxRoot::fromPath(tmpDir);
    const SandboxProfileStore store(root);

    GameConfig seedCfg;
    SettingsSnapshot defaults;
    pp::profile::applySettingsSnapshot(seedCfg, defaults);
    seedCfg.setFov(105);
    seedCfg.setHudEnabled(false);
    seedCfg.setBind("w", "+forward", "");
    store.saveConfig(seedCfg);

    CareerCatalog emptyCatalog;
    MenuController ctrl(store, emptyCatalog);

    const auto defaultDiffs = ctrl.diffSettingsWithDefaults();
    pp::require(defaultDiffs.size() == 2u,
                "diffSettingsWithDefaults reports 2 changed cvars");
    const auto defaultsDiffVm = ctrl.buildCvarsDefaultsDiffViewModel();
    pp::require(defaultsDiffVm.rows.size() == 2u &&
                    defaultsDiffVm.findRow("cl_fov") != nullptr &&
                    defaultsDiffVm.findRow("cl_hud") != nullptr,
                "buildCvarsDefaultsDiffViewModel includes cl_fov and cl_hud");

    const auto intViewVm = ctrl.buildCvarsViewModel({}, CvarFilterScope::All, CvarKind::Int);
    pp::require(intViewVm.findRow("cl_fov") != nullptr &&
                    intViewVm.findRow("cl_hud") == nullptr,
                "MenuController::buildCvarsViewModel forwards kindFilter");

    pp::require(!ctrl.resetSingleSetting("   ").ok,
                "resetSingleSetting rejects whitespace key");
    pp::require(!ctrl.resetSingleSetting("nonexistent_cvar").ok,
                "resetSingleSetting rejects unknown cvar");
    pp::require(ctrl.resetSingleSetting("cl_fov").ok &&
                    store.loadConfig().fov() == defaults.fov,
                "resetSingleSetting restores default cl_fov");
    pp::require(ctrl.dispatchAction("reset_setting", "cl_hud").ok &&
                    store.loadConfig().hudEnabled() == (defaults.hudEnabled ? 1 : 0) &&
                    store.loadConfig().bindForKey("w").has_value(),
                "dispatchAction(reset_setting) restores cl_hud and preserves bind");
    pp::require(ctrl.diffSettingsWithDefaults().empty(),
                "diffSettingsWithDefaults is empty after resetting changed cvars");

    std::filesystem::remove_all(tmpDir);
}

void testBindAndLayoutDiffMerge() {
    using namespace pp::profile;
    using namespace pp::ui;

    // 1) bind diff & merge (added / removed / changed primary & secondary, preserving set/layout/comments)
    GameConfig base;
    {
        pp::ScriptEntry commentEntry;
        commentEntry.kind = pp::ScriptKind::comment;
        commentEntry.comment = "-- header comment";
        base.script.entries.push_back(std::move(commentEntry));
    }
    upsertSetRecord(base.script, "cl_fov", "90", false);
    base.setBind("w", "+forward");
    base.setBind("mouse1", "+attack");
    base.setBind("space", "+jump");
    base.setLayout("s", "screen:mainmenu", "mainmenu.scr");
    base.setLayout("s", "hud", "screens.scr:hudtime", false);
    base.setLayout("h", "gameinfo", "screens.scr:trophydialog", true);

    GameConfig other;
    other.setBind("w", "+forward");                   // unchanged
    other.setBind("mouse1", "+attack", "+altattack"); // secondary changed
    other.setBind("e", "+use");                       // added
    other.setLayout("s", "screen:mainmenu", "mainmenu.scr");             // unchanged
    other.setLayout("h", "hud", "screens.scr:hudtime", false);           // mode changed
    other.setLayout("s", "screen:credit_screen", "screens.scr:credits", true); // added (quoted)

    const auto bindDiffs = base.diffBinds(other);
    pp::require(bindDiffs.size() == 3u, "diffBinds returns 3 differences");
    pp::require(bindDiffs[0].key == "e" &&
                    !bindDiffs[0].baseRecord.has_value() &&
                    bindDiffs[0].otherRecord.has_value(),
                "diffBinds detects added bind 'e'");
    pp::require(bindDiffs[1].key == "mouse1" &&
                    bindDiffs[1].baseRecord.has_value() &&
                    bindDiffs[1].otherRecord.has_value() &&
                    bindDiffs[1].otherRecord->secondaryCommand == "+altattack",
                "diffBinds detects changed secondary bind 'mouse1'");
    pp::require(bindDiffs[2].key == "space" &&
                    bindDiffs[2].baseRecord.has_value() &&
                    !bindDiffs[2].otherRecord.has_value(),
                "diffBinds detects removed bind 'space'");

    GameConfig mergedNoOverwrite = base;
    const std::size_t nBindNoOv = mergedNoOverwrite.mergeBinds(other, false);
    pp::require(nBindNoOv == 1u &&
                    mergedNoOverwrite.bindForKey("e").has_value() &&
                    mergedNoOverwrite.bindForKey("mouse1")->secondaryCommand.empty() &&
                    mergedNoOverwrite.bindForKey("space").has_value() &&
                    mergedNoOverwrite.settingKeysWithPrefix("cl_").size() == 1u &&
                    mergedNoOverwrite.layoutCount() == 3u,
                "mergeBinds(overwriteExisting=false) inserts only missing binds and preserves set/layout");

    GameConfig mergedOverwrite = base;
    const std::size_t nBindOv = mergedOverwrite.mergeBinds(other, true);
    pp::require(nBindOv == 2u &&
                    mergedOverwrite.bindForKey("e")->primaryCommand == "+use" &&
                    mergedOverwrite.bindForKey("mouse1")->secondaryCommand == "+altattack" &&
                    mergedOverwrite.bindForKey("space").has_value() &&
                    mergedOverwrite.mergeBinds(other, true) == 0u,
                "mergeBinds(overwriteExisting=true) updates changed binds and is idempotent");

    // 2) layout diff & merge (quoted flag preservation, preserving set/bind/comments)
    const auto layoutDiffs = base.diffLayouts(other);
    pp::require(layoutDiffs.size() == 3u, "diffLayouts returns 3 differences");
    pp::require(layoutDiffs[0].target == "gameinfo" &&
                    layoutDiffs[0].baseRecord.has_value() &&
                    !layoutDiffs[0].otherRecord.has_value(),
                "diffLayouts detects removed layout 'gameinfo'");
    pp::require(layoutDiffs[1].target == "hud" &&
                    layoutDiffs[1].baseRecord->mode == "s" &&
                    layoutDiffs[1].otherRecord->mode == "h",
                "diffLayouts detects changed layout mode 'hud'");
    pp::require(layoutDiffs[2].target == "screen:credit_screen" &&
                    !layoutDiffs[2].baseRecord.has_value() &&
                    layoutDiffs[2].otherRecord.has_value(),
                "diffLayouts detects added layout 'screen:credit_screen'");

    GameConfig mergedLayoutNoOv = base;
    const std::size_t nLayoutNoOv = mergedLayoutNoOv.mergeLayouts(other, false);
    pp::require(nLayoutNoOv == 1u &&
                    mergedLayoutNoOv.layoutForTarget("screen:credit_screen").has_value() &&
                    mergedLayoutNoOv.layoutForTarget("hud")->mode == "s" &&
                    mergedLayoutNoOv.layoutForTarget("gameinfo").has_value() &&
                    mergedLayoutNoOv.bindCount() == 3u &&
                    mergedLayoutNoOv.script.entries[0].kind == pp::ScriptKind::comment,
                "mergeLayouts(overwriteExisting=false) inserts only missing layouts and preserves bind/comment");

    GameConfig mergedLayoutOv = base;
    const std::size_t nLayoutOv = mergedLayoutOv.mergeLayouts(other, true);
    pp::require(nLayoutOv == 2u &&
                    mergedLayoutOv.layoutForTarget("hud")->mode == "h" &&
                    mergedLayoutOv.layoutForTarget("screen:credit_screen")->screenRef == "screens.scr:credits" &&
                    mergedLayoutOv.mergeLayouts(other, true) == 0u,
                "mergeLayouts(overwriteExisting=true) updates changed layouts and is idempotent");
    bool creditQuoted = false;
    for (const auto& entry : mergedLayoutOv.script.entries) {
        if (entry.kind == pp::ScriptKind::layout && entry.args.size() == 3u &&
            entry.args[1].text == "screen:credit_screen") {
            creditQuoted = entry.args[2].quoted;
            break;
        }
    }
    pp::require(creditQuoted, "mergeLayouts preserves screenRef quoted flag");

    // 3) View models: buildControlsDiffView & buildLayoutsDiffView
    std::vector<ControlBindDiffEntry> ctrlDiffs = {
        {"   ", std::nullopt, ActiveControlBind{"   ", "+noop", {}}},
        {"f", std::nullopt, ActiveControlBind{"f", std::string(kControlReloadCmd), {}}},
        {"g", ActiveControlBind{"g", std::string(kControlBinocularsCmd), {}}, std::nullopt},
        {"mouse1", ActiveControlBind{"mouse1", "+attack", {}},
         ActiveControlBind{"mouse1", "+attack", "+altattack"}},
    };
    const auto ctrlVm = buildControlsDiffView(ctrlDiffs, "   ");
    pp::require(ctrlVm.title == "Control Bind Differences" &&
                    ctrlVm.rows.size() == 3u &&
                    ctrlVm.findRow("f")->badge == "Added" &&
                    ctrlVm.findRow("f")->selected &&
                    !ctrlVm.findRow("f")->tooltip.empty() &&
                    ctrlVm.findRow("g")->badge == "Removed" &&
                    ctrlVm.findRow("mouse1")->badge == "Changed",
                "buildControlsDiffView renders badges, skips blanks, and labels known commands");

    std::vector<pp::ui::LayoutDiffEntry> layDiffs = {
        {"   ", std::nullopt, ActiveLayoutDirective{"s", "   ", "bad.scr"}},
        {"screen:mainmenu", ActiveLayoutDirective{"s", "screen:mainmenu", "mainmenu.scr"},
         ActiveLayoutDirective{"h", "screen:mainmenu", "mainmenu.scr"}},
        {"custom:panel", std::nullopt, ActiveLayoutDirective{"sm", "custom:panel", "custom.scr"}},
    };
    const auto layVm = buildLayoutsDiffView(layDiffs, "   ");
    pp::require(layVm.title == "Layout Differences" &&
                    layVm.rows.size() == 2u &&
                    layVm.findRow("screen:mainmenu")->badge == "Changed" &&
                    layVm.findRow("screen:mainmenu")->selected &&
                    !layVm.findRow("screen:mainmenu")->tooltip.empty() &&
                    layVm.findRow("custom:panel")->badge == "Added",
                "buildLayoutsDiffView renders badges, skips blanks, and labels authentic targets");

    // 4) MenuController helpers backed by sandbox config.cfg
    const std::filesystem::path tmpDir =
        std::filesystem::temp_directory_path() / "pp_menus_saves_bind_layout_diff";
    std::filesystem::remove_all(tmpDir);
    std::filesystem::create_directories(tmpDir);
    const auto root = SandboxRoot::fromPath(tmpDir);
    const SandboxProfileStore store(root);
    store.saveConfig(base);

    const CareerCatalog emptyCatalog;
    MenuController ctrl(store, emptyCatalog);

    const auto ctrlDiffVm = ctrl.buildControlsDiffViewModel(other);
    pp::require(ctrlDiffVm.rows.size() == 3u &&
                    ctrlDiffVm.findRow("e") != nullptr &&
                    ctrlDiffVm.findRow("mouse1") != nullptr &&
                    ctrlDiffVm.findRow("space") != nullptr,
                "MenuController::buildControlsDiffViewModel matches diffBinds");

    const auto layDiffVm = ctrl.buildLayoutsDiffViewModel(other);
    pp::require(layDiffVm.rows.size() == 3u &&
                    layDiffVm.findRow("gameinfo") != nullptr &&
                    layDiffVm.findRow("hud") != nullptr &&
                    layDiffVm.findRow("screen:credit_screen") != nullptr,
                "MenuController::buildLayoutsDiffViewModel matches diffLayouts");

    const auto defLayDiffs = ctrl.diffLayoutsWithDefaults();
    pp::require(!defLayDiffs.empty(),
                "diffLayoutsWithDefaults reports missing/extra layouts");
    const auto defLayVm = ctrl.buildLayoutsDefaultsDiffViewModel();
    pp::require(defLayVm.rows.size() == defLayDiffs.size() &&
                    defLayVm.title == "Layout Differences From Defaults",
                "buildLayoutsDefaultsDiffViewModel returns matching rows and title");

    std::filesystem::remove_all(tmpDir);
}

void testUnifiedConfigDiffMerge() {
    using namespace pp::profile;
    using namespace pp::ui;

    const auto tmpDir = std::filesystem::temp_directory_path() / "pp_unified_config_diff_merge";
    std::filesystem::remove_all(tmpDir);
    std::filesystem::create_directories(tmpDir);

    // 1. GameConfig::diff() and GameConfig::merge()
    GameConfig base;
    {
        pp::ScriptEntry commentEntry;
        commentEntry.kind = pp::ScriptKind::comment;
        commentEntry.line = 1u;
        commentEntry.comment = "// header comment";
        base.script.entries.push_back(std::move(commentEntry));
    }
    base.setFov(90);
    base.setHudEnabled(true);
    base.setBind("W", "+forward", "");
    base.setBind("SPACE", "+jump", "");
    base.setLayout("s", "screen:mainmenu", "mainmenu.scr", false);
    base.setLayout("s", "gameinfo", "screens.scr:missionstartdialog", false);

    GameConfig other;
    other.setFov(105);               // changed
    other.setHudEnabled(true);       // unchanged
    other.setShowWindEnabled(true);  // added
    other.setBind("W", "+forward", "");
    other.setBind("E", "+use", "");  // added
    other.setBind("SPACE", "+crouch", ""); // changed
    other.setLayout("s", "screen:mainmenu", "mainmenu.scr", false);
    other.setLayout("h", "gameinfo", "screens.scr:missionstartdialog", false); // changed
    other.setLayout("s", "screen:credit_screen", "screens.scr:credits", false); // added

    const auto diff = base.diff(other);
    pp::require(!diff.empty(), "unified diff should be non-empty");
    pp::require(diff.settings.size() == 2u, "diff.settings should have cl_fov and cl_showwind");
    pp::require(diff.binds.size() == 2u, "diff.binds should have E and SPACE");
    pp::require(diff.layouts.size() == 2u, "diff.layouts should have gameinfo and credit_screen");
    pp::require(diff.totalCount() == 6u, "diff.totalCount should be 6");

    // Merge without overwriting existing keys.
    GameConfig noOverwrite = base;
    const auto statsNoOw = noOverwrite.merge(other, false);
    pp::require(statsNoOw.settingsMerged == 1u &&
                    statsNoOw.bindsMerged == 1u &&
                    statsNoOw.layoutsMerged == 1u &&
                    statsNoOw.total() == 3u,
                "merge(overwriteExisting=false) should only insert missing entries");
    pp::require(noOverwrite.fov() == 90, "existing cl_fov preserved");
    pp::require(noOverwrite.showWindEnabled() == 1, "missing cl_showwind inserted");
    pp::require(noOverwrite.bindForKey("SPACE")->primaryCommand == "+jump",
                "existing SPACE bind preserved");
    pp::require(noOverwrite.bindForKey("E")->primaryCommand == "+use",
                "missing E bind inserted");
    pp::require(noOverwrite.layoutForTarget("gameinfo")->mode == "s",
                "existing gameinfo layout preserved");
    pp::require(noOverwrite.layoutForTarget("screen:credit_screen").has_value(),
                "missing credit_screen layout inserted");
    pp::require(!noOverwrite.script.entries.empty() &&
                    noOverwrite.script.entries.front().kind == pp::ScriptKind::comment &&
                    noOverwrite.script.entries.front().comment == "// header comment",
                "comment entry preserved after merge");

    // Merge with overwriting existing keys.
    GameConfig withOverwrite = base;
    const auto statsOw = withOverwrite.merge(other, true);
    pp::require(statsOw.settingsMerged == 2u &&
                    statsOw.bindsMerged == 2u &&
                    statsOw.layoutsMerged == 2u &&
                    statsOw.total() == 6u,
                "merge(overwriteExisting=true) should insert and update all diffs");
    pp::require(withOverwrite.diff(other).empty(),
                "after merge(overwriteExisting=true), configs should have no diff");

    // 2. MenuController unified diff view models & merge actions with tracing.
    SandboxRoot root = SandboxRoot::fromPath(tmpDir);
    SandboxProfileStore store(root);
    store.saveConfig(base);

    CareerCatalog catalog;
    ScreenFlowTrace trace;
    MenuController ctrl(store, catalog);
    ctrl.setFlowTrace(&trace);

    const auto unifiedVm = ctrl.buildConfigDiffViewModel(other);
    pp::require(unifiedVm.screenKey == "config_diff" &&
                    unifiedVm.title == "Config Differences" &&
                    unifiedVm.rows.size() == 6u,
                "buildConfigDiffViewModel returns 6 tagged rows");
    pp::require(unifiedVm.findRow("set:cl_fov") != nullptr &&
                    unifiedVm.findRow("set:cl_fov")->title == "[Set] cl_fov" &&
                    unifiedVm.findRow("bind:SPACE") != nullptr &&
                    unifiedVm.findRow("bind:SPACE")->title == "[Bind] SPACE" &&
                    unifiedVm.findRow("layout:gameinfo") != nullptr &&
                    unifiedVm.findRow("layout:gameinfo")->title == "[Layout] gameinfo",
                "buildConfigDiffViewModel tags rows by section");
    pp::require(unifiedVm.summaryLines.size() == 2u &&
                    unifiedVm.summaryLines[0] == "Total: 6" &&
                    unifiedVm.summaryLines[1] == "Settings: 2, Binds: 2, Layouts: 2",
                "buildConfigDiffViewModel summary counts match");

    const auto defVm = ctrl.buildConfigDefaultsDiffViewModel();
    pp::require(defVm.screenKey == "config_diff" &&
                    defVm.title == "Config Differences From Defaults" &&
                    !defVm.rows.empty(),
                "buildConfigDefaultsDiffViewModel returns defaults diff");
    for (const auto& row : defVm.rows) {
        pp::require(row.id.rfind("bind:", 0) != 0,
                    "buildConfigDefaultsDiffViewModel leaves unverified bind defaults empty");
    }

    // Individual merge helpers with overwriteExisting=false.
    pp::require(ctrl.mergeSettingsFromConfig(other, false).ok, "mergeSettingsFromConfig succeeds");
    pp::require(ctrl.mergeBindsFromConfig(other, false).ok, "mergeBindsFromConfig succeeds");
    pp::require(ctrl.mergeLayoutsFromConfig(other, false).ok, "mergeLayoutsFromConfig succeeds");
    const auto afterPartial = store.loadConfig();
    pp::require(afterPartial.fov() == 90 && afterPartial.showWindEnabled() == 1,
                "mergeSettingsFromConfig(false) keeps cl_fov and adds cl_showwind");
    pp::require(afterPartial.bindForKey("E").has_value() &&
                    afterPartial.bindForKey("SPACE")->primaryCommand == "+jump",
                "mergeBindsFromConfig(false) adds E and keeps SPACE");
    pp::require(afterPartial.layoutForTarget("screen:credit_screen").has_value() &&
                    afterPartial.layoutForTarget("gameinfo")->mode == "s",
                "mergeLayoutsFromConfig(false) adds credit_screen and keeps gameinfo");

    // Atomic full merge with overwriteExisting=true.
    pp::require(ctrl.mergeConfigFrom(other, true).ok, "mergeConfigFrom succeeds");
    pp::require(store.loadConfig().diff(other).empty(),
                "mergeConfigFrom(true) brings sandbox config.cfg in sync");
    pp::require(trace.entries().size() == 4u && trace.failureCount() == 0u,
                "all four merge actions recorded in trace with no failures");

    // Corrupt config.cfg fallback for diff view model and failure trace on merge.
    root.writeTextFileAtomic(root.resolveChild(kConfigFileName), "set \"broken\n");
    const auto corruptVm = ctrl.buildConfigDiffViewModel(other);
    pp::require(corruptVm.screenKey == "config_diff" && !corruptVm.rows.empty(),
                "buildConfigDiffViewModel falls back cleanly on corrupt config.cfg");
    const auto failRes = ctrl.mergeConfigFrom(other, true);
    pp::require(!failRes.ok && trace.failureCount() == 1u,
                "mergeConfigFrom fails and records trace on corrupt config.cfg");

    std::filesystem::remove_all(tmpDir);
}

void testConfigBackupsAndRestore() {
    using namespace pp::profile;
    using namespace pp::ui;

    const auto tmpDir =
        std::filesystem::temp_directory_path() / "pp_menus_saves_config_backups_test";
    std::filesystem::remove_all(tmpDir);
    std::filesystem::create_directories(tmpDir);

    SandboxRoot root = SandboxRoot::fromPath(tmpDir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    ScreenFlowTrace trace;
    MenuController ctrl(store, catalog);
    ctrl.setFlowTrace(&trace);

    // 1. Missing config.cfg and missing backup return false / empty cleanly.
    pp::require(!store.backupConfig("initial"),
                "backupConfig returns false when config.cfg is missing");
    pp::require(store.listConfigBackups().empty(),
                "listConfigBackups empty before any backup");
    pp::require(!store.loadConfigBackup("initial").has_value(),
                "loadConfigBackup returns nullopt when missing");
    pp::require(!store.restoreConfig("initial"),
                "restoreConfig returns false when missing");
    pp::require(!store.deleteConfigBackup("initial"),
                "deleteConfigBackup returns false when missing");

    // MenuController reports clean failure traces for missing config/backup.
    pp::require(!ctrl.backupConfig("initial").ok &&
                    !ctrl.restoreConfig("initial").ok &&
                    !ctrl.deleteConfigBackup("initial").ok,
                "MenuController backup/restore/delete fail cleanly when missing");
    pp::require(trace.failureCount() == 3u,
                "MenuController records failures for missing config/backup");

    // 2. Seed config.cfg with comment, duplicate set, bind, and layout; verify summary().
    GameConfig base;
    pp::ScriptEntry commentEntry;
    commentEntry.kind = pp::ScriptKind::comment;
    commentEntry.comment = "-- backup test header";
    base.script.entries.push_back(commentEntry);
    base.setFov(90);
    pp::ScriptEntry dupFov;
    dupFov.kind = pp::ScriptKind::set;
    dupFov.command = "set";
    dupFov.args.push_back({"cl_fov", false});
    dupFov.args.push_back({"95", false});
    dupFov.setInt = 95;
    base.script.entries.push_back(dupFov); // duplicate raw entry -> active count stays 1
    base.setShowWindEnabled(true);
    base.setBind("SPACE", "+jump", "");
    base.setLayout("s", "gameinfo", "screens.scr:missionstartdialog");

    const auto sum = base.summary();
    pp::require(sum.commentCount == 1u &&
                    sum.setEntryCount == 3u &&
                    sum.bindEntryCount == 1u &&
                    sum.layoutEntryCount == 1u &&
                    sum.activeSettingCount == 2u &&
                    sum.activeBindCount == 1u &&
                    sum.activeLayoutCount == 1u &&
                    sum.totalEntries() == 6u,
                "GameConfig::summary reports raw and active counts accurately");

    store.saveConfig(base);

    // 3. Create two named backups via MenuController and store, verify sorted listing.
    pp::require(ctrl.backupConfig("zeta").ok, "backupConfig zeta succeeds");
    pp::require(ctrl.backupConfig("alpha").ok, "backupConfig alpha succeeds");
    const auto backups = ctrl.listConfigBackups();
    pp::require(backups.size() == 2u && backups[0] == "alpha" && backups[1] == "zeta",
                "listConfigBackups returns sorted snapshot names without .cfg");

    const auto loadedAlpha = store.loadConfigBackup("alpha");
    pp::require(loadedAlpha.has_value() &&
                    loadedAlpha->fov() == 95 &&
                    loadedAlpha->showWindEnabled() == 1 &&
                    loadedAlpha->bindForKey("SPACE")->primaryCommand == "+jump" &&
                    loadedAlpha->layoutForTarget("gameinfo")->mode == "s" &&
                    !loadedAlpha->script.entries.empty() &&
                    loadedAlpha->script.entries.front().kind == pp::ScriptKind::comment &&
                    loadedAlpha->script.entries.front().comment == "-- backup test header",
                "loadConfigBackup preserves comments, set, bind, and layout entries");

    // 4. Modify live config.cfg and diff against backup.
    GameConfig modified = base;
    modified.setFov(110);
    modified.setBind("E", "+use", "");
    modified.setLayout("s", "screen:credit_screen", "screens.scr:credits");
    store.saveConfig(modified);

    const auto diffVm = ctrl.buildConfigBackupDiffViewModel("alpha");
    pp::require(diffVm.has_value() &&
                    diffVm->screenKey == "config_diff" &&
                    diffVm->title == "Config Differences vs alpha" &&
                    diffVm->rows.size() == 3u,
                "buildConfigBackupDiffViewModel reports 3 diffs against alpha");
    pp::require(!ctrl.buildConfigBackupDiffViewModel("does_not_exist").has_value(),
                "buildConfigBackupDiffViewModel returns nullopt for missing backup");
    pp::require(!ctrl.buildConfigBackupDiffViewModel("   ").has_value(),
                "buildConfigBackupDiffViewModel returns nullopt for blank name");

    // 5. Merge from backup with overwriteExisting=false preserves modified cl_fov=110.
    GameConfig minimal;
    minimal.setFov(75);
    minimal.setHudEnabled(false);
    store.saveConfig(minimal);

    pp::require(ctrl.mergeConfigFromBackup("alpha", false).ok,
                "mergeConfigFromBackup(false) succeeds");
    const auto afterMerge = store.loadConfig();
    pp::require(afterMerge.fov() == 75 &&
                    afterMerge.hudEnabled() == 0 &&
                    afterMerge.showWindEnabled() == 1 &&
                    afterMerge.bindForKey("SPACE").has_value() &&
                    afterMerge.layoutForTarget("gameinfo").has_value(),
                "mergeConfigFromBackup(false) keeps existing fov and adds missing entries");

    // 6. Full restoreConfig brings live config.cfg back to alpha snapshot.
    pp::require(ctrl.restoreConfig("alpha").ok, "restoreConfig alpha succeeds");
    pp::require(store.loadConfig().diff(*loadedAlpha).empty(),
                "restoreConfig restores exact alpha state");

    // 7. Corrupt backup is rejected without clobbering live config.cfg.
    const auto corruptPath = root.resolveNested({kConfigBackupsDirName, "bad.cfg"});
    root.writeTextFileAtomic(corruptPath, "set \"unterminated\n");
    pp::require(!ctrl.restoreConfig("bad").ok,
                "restoreConfig fails on corrupt backup");
    pp::require(store.loadConfig().fov() == 95,
                "live config.cfg unchanged after failed corrupt restore");

    // 8. Delete backup cleanly and reject invalid/traversal snapshot names.
    pp::require(ctrl.deleteConfigBackup("zeta").ok, "deleteConfigBackup zeta succeeds");
    pp::require(ctrl.listConfigBackups().size() == 2u,
                "listConfigBackups has alpha and bad after deleting zeta");
    pp::require(!ctrl.backupConfig("   ").ok &&
                    !ctrl.backupConfig("../escape").ok &&
                    !ctrl.restoreConfig("CON").ok &&
                    !ctrl.deleteConfigBackup("bad|name").ok,
                "backup/restore/delete reject blank, traversal, reserved, and forbidden names");

    // 9. Corrupt live config.cfg causes backupConfig to fail without throwing.
    root.writeTextFileAtomic(root.resolveChild(kConfigFileName), "set \"broken\n");
    pp::require(!ctrl.backupConfig("after_corrupt").ok &&
                    !ctrl.lastStatusMessage().empty(),
                "backupConfig fails cleanly with status message on corrupt live config.cfg");

    std::filesystem::remove_all(tmpDir);
}

void testConfigBackupManagementAndDispatchActions() {
    using namespace pp::profile;
    using namespace pp::ui;

    const auto tmpDir = std::filesystem::temp_directory_path() / "pp_menus_saves_cfg_backup_mgr";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir);

    const auto root = SandboxRoot::fromPath(tmpDir);
    SandboxProfileStore store(root);
    const CareerCatalog catalog =
        CareerCatalog::build(pp::MissionScript{}, pp::ProjectileScript{}, pp::EquipmentScript{}, nullptr);
    ScreenFlowTrace trace;
    MenuController ctrl(store, catalog);
    ctrl.setFlowTrace(&trace);

    // 1. Empty backup state & view model.
    pp::require(!ctrl.configBackupExists("alpha") &&
                    !store.copyConfigBackup("alpha", "beta") &&
                    !store.renameConfigBackup("alpha", "beta") &&
                    store.clearConfigBackups() == 0u,
                "empty backup store reports missing and clears 0");
    const auto emptyVm = ctrl.buildConfigBackupsViewModel();
    pp::require(emptyVm.screenKey == "config_backups" &&
                    emptyVm.rows.empty() &&
                    emptyVm.summaryLines.size() == 1u &&
                    emptyVm.summaryLines[0] == "Backups: 0",
                "empty buildConfigBackupsViewModel shape");
    pp::require(emptyVm.findAction("backup_config") && emptyVm.findAction("backup_config")->enabled &&
                    emptyVm.findAction("restore_config") && !emptyVm.findAction("restore_config")->enabled &&
                    emptyVm.findAction("clear_config_backups") && !emptyVm.findAction("clear_config_backups")->enabled,
                "empty backup view disables restore/clear actions");

    // 2. Seed config.cfg and create backups via dispatchAction.
    GameConfig cfg;
    cfg.script = pp::parseSaveScript(
        "-- base comment\n"
        "set cl_fov 75\n"
        "bind space \"+jump\" \"\"\n"
        "layout s screen:mainmenu mainmenu.scr\n");
    store.saveConfig(cfg);

    pp::require(ctrl.dispatchAction("backup_config", "base").ok &&
                    ctrl.configBackupExists("base"),
                "dispatchAction backup_config creates base backup");
    pp::require(ctrl.dispatchAction("copy_config_backup", "base=copy1").ok &&
                    ctrl.configBackupExists("copy1"),
                "dispatchAction copy_config_backup duplicates backup");
    pp::require(ctrl.dispatchAction("rename_config_backup", "copy1=renamed").ok &&
                    !ctrl.configBackupExists("copy1") &&
                    ctrl.configBackupExists("renamed"),
                "dispatchAction rename_config_backup moves backup");

    // Self-rename validates and succeeds cleanly.
    pp::require(ctrl.renameConfigBackup("renamed", "renamed").ok &&
                    ctrl.configBackupExists("renamed"),
                "self-rename preserves backup");

    // Bad dispatch payloads fail cleanly.
    pp::require(!ctrl.dispatchAction("copy_config_backup", "no_equals").ok &&
                    !ctrl.dispatchAction("copy_config_backup", " =dst").ok &&
                    !ctrl.dispatchAction("rename_config_backup", "old= ").ok &&
                    !ctrl.dispatchAction("merge_config_backup", "base|bogus").ok &&
                    !ctrl.dispatchAction("merge_config_backup", " ").ok,
                "dispatchAction rejects malformed backup payloads");

    // 3. Merge from backup with keep vs overwrite modes via dispatchAction.
    GameConfig live;
    live.script = pp::parseSaveScript(
        "set cl_fov 90\n"
        "set cl_hud 1\n");
    store.saveConfig(live);
    pp::require(ctrl.dispatchAction("merge_config_backup", "base|keep").ok,
                "dispatchAction merge_config_backup keep mode succeeds");
    auto afterKeep = store.loadConfig();
    pp::require(getLastSetValue(afterKeep.script, "cl_fov") == "90" &&
                    getLastSetValue(afterKeep.script, "cl_hud") == "1" &&
                    getLastBindRecord(afterKeep.script, "space").has_value() &&
                    getLastLayoutRecord(afterKeep.script, "screen:mainmenu").has_value(),
                "keep mode preserves live cl_fov and merges missing bind/layout");
    pp::require(ctrl.dispatchAction("merge_config_backup", "base|overwrite").ok,
                "dispatchAction merge_config_backup overwrite mode succeeds");
    auto afterOverwrite = store.loadConfig();
    pp::require(getLastSetValue(afterOverwrite.script, "cl_fov") == "75",
                "overwrite mode updates live cl_fov from backup");

    // 4. Corrupt backup + non-.cfg file + subdirectory handling.
    const auto backupsDir = root.resolveChild(kConfigBackupsDirName);
    root.writeTextFileAtomic(root.resolveNested({kConfigBackupsDirName, "corrupt.cfg"}),
                             "set \"unterminated\n");
    root.writeTextFileAtomic(root.resolveNested({kConfigBackupsDirName, "notes.txt"}),
                             "keep me\n");
    std::filesystem::create_directories(root.resolveNested({kConfigBackupsDirName, "dir_target.cfg"}));

    pp::require(!ctrl.copyConfigBackup("corrupt", "copy_bad").ok &&
                    !ctrl.configBackupExists("copy_bad") &&
                    !ctrl.renameConfigBackup("corrupt", "ren_bad").ok &&
                    !ctrl.copyConfigBackup("base", "dir_target").ok &&
                    !ctrl.renameConfigBackup("base", "dir_target").ok,
                "copy/rename reject corrupt source and directory destination");

    const auto vm = ctrl.buildConfigBackupsViewModel("Saved Backups");
    pp::require(vm.title == "Saved Backups" &&
                    vm.rows.size() == 3u &&
                    vm.summaryLines.size() == 2u &&
                    vm.summaryLines[0] == "Backups: 3" &&
                    vm.summaryLines[1] == "Valid: 2, Corrupt: 1",
                "buildConfigBackupsViewModel reports valid and corrupt backups");
    const ScreenRow* corruptRow = vm.findRow("corrupt");
    const ScreenRow* baseRow = vm.findRow("base");
    pp::require(corruptRow != nullptr && corruptRow->badge == "Corrupt" && corruptRow->locked &&
                    baseRow != nullptr && baseRow->badge == "Valid" &&
                    baseRow->subtitle == "1 set, 1 bind, 1 layout, 1 comment",
                "backup rows expose accurate badges, locking, and summary counts");

    // 5. Restore, delete, and clear via dispatchAction leave notes.txt and dir_target.cfg intact.
    pp::require(ctrl.dispatchAction("restore_config", "base").ok &&
                    ctrl.dispatchAction("delete_config_backup", "renamed").ok &&
                    !ctrl.configBackupExists("renamed"),
                "dispatchAction restore_config and delete_config_backup succeed");
    pp::require(ctrl.dispatchAction("clear_config_backups").ok &&
                    store.listConfigBackups().empty() &&
                    std::filesystem::is_regular_file(backupsDir / "notes.txt") &&
                    std::filesystem::is_directory(backupsDir / "dir_target.cfg"),
                "clear_config_backups removes *.cfg backups and leaves non-.cfg/dirs intact");

    // Verify trace recorded backup actions cleanly.
    pp::require(!trace.entries().empty() &&
                    trace.entries().back().actionId == "clear_config_backups" &&
                    trace.entries().back().ok,
                "flow trace records backup dispatch actions");

    std::filesystem::remove_all(tmpDir, ec);
}

void testProfileCopyRenameAndEpisodeMarkers() {
    using namespace pp::ui;

    ScopedTempDir tmp("profile_copy_rename");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const pp::profile::SandboxProfileStore store(root);

    pp::require(!store.profileExists("Missing"), "profile: missing does not exist");
    pp::require(store.listProfileEpisodeMarkers("Missing").empty(),
                "profile: missing has no episode markers");
    pp::require(!store.copyProfile("Missing", "Clone"),
                "profile: copy missing returns false");
    pp::require(!store.renameProfile("Missing", "Renamed"),
                "profile: rename missing returns false");

    CareerCatalog catalog;
    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    pp::require(ctrl.createHunter("Alpha").ok, "profile: create Alpha");
    pp::require(store.profileExists("Alpha"), "profile: Alpha exists");

    // Seed trophies, episode markers, and a stray non-episode file.
    pp::TrophyObserved trophy;
    trophy.header = {1, 2, 3};
    trophy.firstWord = "Rex";
    trophy.secondWord = "male";
    trophy.rowValues = {10, 20, 30, 40, 50, 60, 70, 80, 90};
    trophy.subsequentLines = {"1200.5", "Mission11"};
    store.saveTrophies("Alpha", trophy);

    pp::EpisodeMarker m21;
    m21.firstDigit = 2;
    m21.secondDigit = 1;
    m21.token = "BCDEF";
    store.saveEpisodeMarker("Alpha", m21);
    pp::EpisodeMarker m12;
    m12.firstDigit = 1;
    m12.secondDigit = 2;
    m12.token = "ABCDE";
    store.saveEpisodeMarker("Alpha", m12);
    // Stray file should be ignored by listProfileEpisodeMarkers.
    root.writeTextFileAtomic(root.resolveNested({"profiles", "Alpha", "notes.txt"}), "ignore");
    root.writeTextFileAtomic(root.resolveNested({"profiles", "Alpha", "ep99.dat"}), "BAD!!");

    const auto markers = store.listProfileEpisodeMarkers("Alpha");
    pp::require(markers.size() == 2u && markers[0] == "ep12.dat" && markers[1] == "ep21.dat",
                "profile: sorted valid episode markers only");

    // Self-copy and self-rename validate and return true.
    pp::require(store.copyProfile("Alpha", "Alpha"), "profile: self-copy succeeds");
    pp::require(store.renameProfile("Alpha", "Alpha"), "profile: self-rename succeeds");

    // Dispatch copy_hunter via ProfileSelect.
    pp::require(ctrl.flow().transitionTo(ScreenId::ProfileSelect).ok,
                "profile: transition to ProfileSelect");
    const auto badCopy = ctrl.dispatchAction("copy_hunter", "Alpha");
    pp::require(!badCopy.ok &&
                    badCopy.error.find("expected '<sourceName>=<destName>'") != std::string::npos,
                "profile: malformed copy_hunter rejected");
    const auto badCopyEmpty = ctrl.dispatchAction("copy_hunter", "Alpha=   ");
    pp::require(!badCopyEmpty.ok, "profile: whitespace dest copy_hunter rejected");

    const std::size_t beforeCopy = trace.entries().size();
    pp::require(ctrl.dispatchAction("copy_hunter", "Alpha=Beta").ok,
                "profile: dispatch copy_hunter Alpha=Beta");
    pp::require(trace.entries().size() == beforeCopy + 1u &&
                    trace.entries().back().actionId == "copy_hunter" &&
                    trace.entries().back().ok,
                "profile: copy_hunter records single trace entry");
    pp::require(store.profileExists("Beta"), "profile: Beta created");

    const auto betaLoaded = pp::profile::loadProfileState(store, "Beta");
    pp::require(betaLoaded.has_value() && betaLoaded->name == "Beta",
                "profile: copied DinoPrefs hunter_name updated to Beta");
    const auto betaTrophies = store.loadTrophies("Beta");
    pp::require(betaTrophies.has_value() && betaTrophies->observed.has_value() &&
                    betaTrophies->observed->firstWord == "Rex",
                "profile: copied trophies.txt preserved");
    const auto betaMarkers = store.listProfileEpisodeMarkers("Beta");
    pp::require(betaMarkers.size() == 2u && betaMarkers[0] == "ep12.dat" && betaMarkers[1] == "ep21.dat",
                "profile: copied episode markers preserved");

    // Existing destination collision is rejected for both copy and rename.
    bool copyCollided = false;
    try {
        (void)store.copyProfile("Alpha", "Beta");
    } catch (const std::exception&) {
        copyCollided = true;
    }
    pp::require(copyCollided, "profile: copy refuses existing destination");

    bool renameCollided = false;
    try {
        (void)store.renameProfile("Alpha", "Beta");
    } catch (const std::exception&) {
        renameCollided = true;
    }
    pp::require(renameCollided, "profile: rename refuses existing destination");

    // Select Alpha, arm delete confirmation, then rename Alpha -> Gamma via dispatchAction.
    pp::require(ctrl.selectHunter("Alpha").ok, "profile: select Alpha");
    pp::require(store.loadConfig().lastHunter() == "Alpha", "profile: last_hunter is Alpha");
    pp::require(ctrl.flow().transitionTo(ScreenId::ProfileSelect).ok,
                "profile: back to ProfileSelect");
    pp::require(ctrl.requestDeleteHunter("Alpha").ok, "profile: arm pending delete for Alpha");

    const auto badRename = ctrl.dispatchAction("rename_hunter", "Alpha");
    pp::require(!badRename.ok &&
                    badRename.error.find("expected '<oldName>=<newName>'") != std::string::npos,
                "profile: malformed rename_hunter rejected");

    const std::size_t beforeRename = trace.entries().size();
    pp::require(ctrl.dispatchAction("rename_hunter", "Alpha=Gamma").ok,
                "profile: dispatch rename_hunter Alpha=Gamma");
    pp::require(trace.entries().size() == beforeRename + 1u &&
                    trace.entries().back().actionId == "rename_hunter" &&
                    trace.entries().back().ok,
                "profile: rename_hunter records single trace entry");
    pp::require(!store.profileExists("Alpha") && store.profileExists("Gamma"),
                "profile: Alpha moved to Gamma");
    pp::require(ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "Gamma",
                "profile: activeProfile name updated to Gamma");
    pp::require(store.loadConfig().lastHunter() == "Gamma",
                "profile: config.cfg last_hunter updated to Gamma");
    const auto gammaLoaded = pp::profile::loadProfileState(store, "Gamma");
    pp::require(gammaLoaded.has_value() && gammaLoaded->name == "Gamma",
                "profile: renamed DinoPrefs hunter_name updated to Gamma");

    // Pending delete target followed the rename so confirmDeleteHunter deletes Gamma.
    pp::require(ctrl.confirmDeleteHunter().ok, "profile: confirmDeleteHunter deletes renamed Gamma");
    pp::require(!store.profileExists("Gamma"), "profile: Gamma deleted");

    // Corrupt DinoPrefs.txt blocks both copyProfile and renameProfile cleanly.
    store.createProfile("Corrupt");
    root.writeTextFileAtomic(root.resolveNested({"profiles", "Corrupt", "DinoPrefs.txt"}),
                             "set \"unterminated\n");
    bool copyCorruptThrew = false;
    try {
        (void)store.copyProfile("Corrupt", "CorruptCopy");
    } catch (const std::exception&) {
        copyCorruptThrew = true;
    }
    pp::require(copyCorruptThrew && !store.profileExists("CorruptCopy"),
                "profile: corrupt copy rejected without creating destination");

    bool renameCorruptThrew = false;
    try {
        (void)store.renameProfile("Corrupt", "CorruptMoved");
    } catch (const std::exception&) {
        renameCorruptThrew = true;
    }
    pp::require(renameCorruptThrew && store.profileExists("Corrupt") &&
                    !store.profileExists("CorruptMoved"),
                "profile: corrupt rename rejected leaving source intact");

    // Directory target squatting at destination DinoPrefs.txt blocks copyProfile.
    std::filesystem::create_directories(root.resolveNested({"profiles", "Squat", "DinoPrefs.txt"}));
    bool copyDirThrew = false;
    try {
        (void)store.copyProfile("Beta", "Squat");
    } catch (const std::exception&) {
        copyDirThrew = true;
    }
    pp::require(copyDirThrew, "profile: copy refuses existing destination profile dir");
}

void testProfileSummariesAndEpisodeMarkerCleanup() {
    ScopedTempDir tmp("profile_summaries_and_markers");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    pp::profile::SandboxProfileStore store(root);

    pp::ui::CareerCatalog emptyCat;
    pp::ui::MenuController ctrl(store, emptyCat);

    // 1) Valid profile with DinoPrefs, trophies, completed mission, and episode markers.
    pp::ui::HunterProfileState alpha;
    alpha.name = "Alpha";
    alpha.credits = 1200;
    alpha.totalEarned = 2400;
    alpha.unlockedEpisode = pp::ui::EpisodeRank{2, 3};
    alpha.equippedWeaponId = "Rifle1";
    alpha.completedMissions.insert("Mission11");
    alpha.completedMissions.insert("Mission12");
    alpha.trophies.push_back(pp::ui::TrophyRecord{"TRex", "male", 5100, "cretaceous11.zon", "Mission11"});
    pp::profile::saveProfileState(store, alpha, true);
    store.saveEpisodeMarker("Alpha", pp::EpisodeMarker{1, 1, "ABCDE"});
    store.saveEpisodeMarker("Alpha", pp::EpisodeMarker{2, 1, "FGHIJ"});
    store.saveEpisodeMarker("Alpha", pp::EpisodeMarker{2, 3, "KLMNO"});

    // 2) Bare profile directory without DinoPrefs.txt.
    store.createProfile("Bare");

    // 3) Corrupt profile directory with malformed DinoPrefs.txt.
    store.createProfile("Broken");
    root.writeTextFileAtomic(
        root.resolveNested({"profiles", "Broken", pp::profile::kDinoPrefsFileName}),
        "set hunter_name \"unterminated\r\n");

    // 4) Episode marker deletion & clearing.
    pp::require(store.deleteProfileEpisodeMarker("Alpha", 2, 1),
                "marker cleanup: deletes existing ep21.dat");
    pp::require(!store.deleteProfileEpisodeMarker("Alpha", 2, 1),
                "marker cleanup: returns false for missing ep21.dat");
    pp::require(store.listProfileEpisodeMarkers("Alpha").size() == 2u,
                "marker cleanup: two markers remain after deleting ep21.dat");

    // 5) Missing profile summary.
    const auto missingSum = pp::profile::loadProfileSummary(store, "NoSuchHunter");
    pp::require(!missingSum.exists && !missingSum.valid && !missingSum.error.empty(),
                "summary: missing profile reports exists=false valid=false");

    // 6) loadProfileSummary & listProfileSummaries across valid/bare/corrupt.
    const auto alphaSum = pp::profile::loadProfileSummary(store, "Alpha");
    pp::require(alphaSum.exists && alphaSum.valid && alphaSum.hasDinoPrefs && alphaSum.hasTrophies &&
                    alphaSum.credits == 1200 && alphaSum.totalEarned == 2400 &&
                    alphaSum.trophyCount == 1u && alphaSum.completedMissionCount == 2u &&
                    alphaSum.unlockedEpisode.baseEpisode == 2 &&
                    alphaSum.unlockedEpisode.subEpisode == 3 &&
                    alphaSum.equippedWeaponId == "Rifle1" &&
                    alphaSum.episodeMarkerCount == 2u,
                "summary: Alpha fields match saved state");

    const auto allSums = pp::profile::listProfileSummaries(store);
    pp::require(allSums.size() == 3u &&
                    allSums[0].name == "Alpha" && allSums[0].valid &&
                    allSums[1].name == "Bare" && allSums[1].valid && !allSums[1].hasDinoPrefs &&
                    allSums[2].name == "Broken" && !allSums[2].valid && !allSums[2].error.empty(),
                "summary: listProfileSummaries returns sorted entries and isolates corrupt profile");

    // 7) MenuController view models.
    pp::require(!ctrl.buildProfileSummaryViewModel("   ").has_value() &&
                    !ctrl.buildProfileSummaryViewModel("NoSuchHunter").has_value(),
                "ctrl summary: empty/missing return nullopt");

    pp::require(ctrl.selectHunter("Alpha").ok, "ctrl summary: select Alpha");
    const auto alphaVm = ctrl.buildProfileSummaryViewModel("Alpha");
    pp::require(alphaVm.has_value() &&
                    alphaVm->screenKey == "profile_summary" &&
                    alphaVm->creditsBadge == "CREDIT: $1200" &&
                    alphaVm->findRow("DinoPrefs.txt") != nullptr &&
                    alphaVm->findRow("DinoPrefs.txt")->value == "Present" &&
                    alphaVm->findRow("trophies.txt") != nullptr &&
                    alphaVm->findRow("trophies.txt")->value == "Present" &&
                    alphaVm->findRow("ep11.dat") != nullptr &&
                    alphaVm->findRow("ep23.dat") != nullptr,
                "ctrl summary: Alpha view model contains files, markers, and credits badge");

    const auto brokenVm = ctrl.buildProfileSummaryViewModel("Broken");
    pp::require(brokenVm.has_value() &&
                    !brokenVm->summaryLines.empty() &&
                    brokenVm->summaryLines[0].find("Corrupt") != std::string::npos,
                "ctrl summary: Broken view model reports Corrupt status cleanly");

    const auto listVm = ctrl.buildProfileSummariesViewModel();
    pp::require(listVm.screenKey == "profile_summaries" &&
                    listVm.rows.size() == 3u &&
                    listVm.rows[0].id == "Alpha" && listVm.rows[0].badge == "Active" &&
                    listVm.rows[1].id == "Bare" && listVm.rows[1].value == "NoPrefs" &&
                    listVm.rows[2].id == "Broken" && listVm.rows[2].badge == "Corrupt" &&
                    listVm.summaryLines.size() == 2u &&
                    listVm.summaryLines[1] == "Corrupt: 1",
                "ctrl summary: buildProfileSummariesViewModel flags Active, NoPrefs, and Corrupt");

    // 8) Clear remaining episode markers and verify.
    pp::require(store.clearProfileEpisodeMarkers("Alpha") == 2u &&
                    store.listProfileEpisodeMarkers("Alpha").empty() &&
                    store.clearProfileEpisodeMarkers("Alpha") == 0u,
                "marker cleanup: clearProfileEpisodeMarkers removes all markers idempotently");
}

void testProfileDiffAndEpisodeMarkerControllerActions() {
    using namespace pp::profile;
    using namespace pp::ui;

    // 1) Pure in-memory diffProfileStates: identical states.
    HunterProfileState a;
    a.name = "Alpha";
    a.credits = 1000;
    a.totalEarned = 250;
    a.unlockedEpisode = EpisodeRank{1, 2};
    a.ownedWeapons = {"RifleA"};
    a.ownedEquipment = {"Scope1"};
    a.equippedWeaponId = "RifleA";
    a.equippedWeaponIds = {"RifleA"};
    a.equippedEquipmentIds = {"Scope1"};
    a.completedMissions = {"Mission11"};
    a.trophies.push_back(TrophyRecord{"TRex", "male", 4200, "z1", "Mission11"});

    const ProfileDiff eq = diffProfileStates(a, a, {"ep11.dat"}, {"ep11.dat"});
    pp::require(eq.valid && eq.equal && !eq.creditsChanged && !eq.trophyCountChanged &&
                    eq.addedWeapons.empty() && eq.removedWeapons.empty() &&
                    eq.addedEpisodeMarkers.empty() && eq.removedEpisodeMarkers.empty(),
                "profile diff: identical states report equal");

    // 2) In-memory diffProfileStates: differences across all tracked fields.
    HunterProfileState b = a;
    b.name = "Beta";
    b.credits = 1500;
    b.totalEarned = 900;
    b.unlockedEpisode = EpisodeRank{2, 1};
    b.ownedWeapons = {"RifleA", "RifleB"};
    b.ownedEquipment = {"Binoculars"};
    b.equippedWeaponId = "RifleB";
    b.equippedWeaponIds = {"RifleB", "RifleA"};
    b.equippedEquipmentIds = {"Binoculars"};
    b.completedMissions = {"Mission11", "Mission12"};
    b.trophies.push_back(TrophyRecord{"Raptor", "female", 310, "z2", "Mission12"});

    const ProfileDiff d = diffProfileStates(a, b, {"ep11.dat", "ep12.dat"}, {"ep11.dat", "ep21.dat"});
    pp::require(d.valid && !d.equal &&
                    d.creditsChanged && d.baseCredits == 1000 && d.otherCredits == 1500 &&
                    d.totalEarnedChanged && d.baseTotalEarned == 250 && d.otherTotalEarned == 900 &&
                    d.unlockedEpisodeChanged &&
                    d.equippedWeaponChanged && d.equippedWeaponsChanged &&
                    d.addedWeapons.size() == 1u && d.addedWeapons[0] == "RifleB" &&
                    d.removedWeapons.empty() &&
                    d.addedEquipment.size() == 1u && d.addedEquipment[0] == "Binoculars" &&
                    d.removedEquipment.size() == 1u && d.removedEquipment[0] == "Scope1" &&
                    d.addedEquippedEquipment.size() == 1u && d.addedEquippedEquipment[0] == "Binoculars" &&
                    d.removedEquippedEquipment.size() == 1u && d.removedEquippedEquipment[0] == "Scope1" &&
                    d.addedMissions.size() == 1u && d.addedMissions[0] == "Mission12" &&
                    d.trophyCountChanged && d.baseTrophyCount == 1u && d.otherTrophyCount == 2u &&
                    d.addedEpisodeMarkers.size() == 1u && d.addedEpisodeMarkers[0] == "ep21.dat" &&
                    d.removedEpisodeMarkers.size() == 1u && d.removedEpisodeMarkers[0] == "ep12.dat",
                "profile diff: detects differences across all tracked fields");

    // 3) Sandboxed diffProfiles + MenuController helpers & dispatch actions.
    ScopedTempDir tmp("profile_diff_actions");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    saveProfileState(store, a, true);
    store.saveEpisodeMarker("Alpha", pp::EpisodeMarker{1, 1, "ABCDE"});
    store.saveEpisodeMarker("Alpha", pp::EpisodeMarker{1, 2, "BCDEF"});
    saveProfileState(store, b, true);
    store.saveEpisodeMarker("Beta", pp::EpisodeMarker{1, 1, "ABCDE"});
    store.saveEpisodeMarker("Beta", pp::EpisodeMarker{2, 1, "CDEFG"});

    const ProfileDiff diskDiff = diffProfiles(store, "Alpha", "Beta");
    pp::require(diskDiff.valid && !diskDiff.equal && diskDiff.creditsChanged &&
                    diskDiff.addedWeapons.size() == 1u &&
                    diskDiff.addedEpisodeMarkers.size() == 1u &&
                    diskDiff.removedEpisodeMarkers.size() == 1u,
                "profile diff: diffProfiles compares sandboxed profiles on disk");

    const ProfileDiff missingDiff = diffProfiles(store, "Alpha", "MissingHunter");
    pp::require(!missingDiff.valid && !missingDiff.equal && !missingDiff.error.empty(),
                "profile diff: missing profile returns valid=false");

    bool threwInvalid = false;
    try {
        (void)diffProfiles(store, "../escape", "Beta");
    } catch (const std::exception&) {
        threwInvalid = true;
    }
    pp::require(threwInvalid, "profile diff: rejects traversal component names");

    // Corrupt a profile and verify diffProfiles returns valid=false without throwing.
    store.createProfile("CorruptHunter");
    root.writeTextFileAtomic(root.resolveNested({"profiles", "CorruptHunter", kDinoPrefsFileName}),
                             "set hunter_name \"broken\r\n");
    const ProfileDiff corruptDiff = diffProfiles(store, "Alpha", "CorruptHunter");
    pp::require(!corruptDiff.valid && !corruptDiff.equal && !corruptDiff.error.empty(),
                "profile diff: corrupt profile returns valid=false without throwing");

    CareerCatalog cat;
    ScreenFlowTrace trace;
    MenuController ctrl(store, cat);
    ctrl.setFlowTrace(&trace);

    const auto diffVm = ctrl.buildProfileDiffViewModel("Alpha", "Beta");
    pp::require(diffVm.screenId == ScreenId::ProfileSelect &&
                    diffVm.screenKey == "profile_diff" &&
                    diffVm.creditsBadge == formatCreditsBadge(1500) &&
                    !diffVm.rows.empty(),
                "ctrl diff: buildProfileDiffViewModel populates rows and credits badge");

    const auto eqVm = ctrl.buildProfileDiffViewModel("Alpha", "Alpha");
    pp::require(eqVm.rows.size() == 1u && eqVm.rows[0].badge == "Equal",
                "ctrl diff: equal profiles show Equal row");

    const auto errVm = ctrl.buildProfileDiffViewModel("Alpha", "CorruptHunter");
    pp::require(errVm.rows.size() == 1u && errVm.rows[0].badge == "Error",
                "ctrl diff: corrupt profile diff shows Error row");

    // Move to ProfileSelect and exercise delete_episode_marker / clear_episode_markers actions.
    pp::require(ctrl.dispatchAction("profiles").ok, "ctrl marker: enter ProfileSelect");
    pp::require(!ctrl.dispatchAction("delete_episode_marker", "Alpha").ok,
                "ctrl marker: rejects malformed payload without colon");
    pp::require(!ctrl.dispatchAction("delete_episode_marker", "Alpha:1").ok,
                "ctrl marker: rejects malformed payload with 1 digit");
    pp::require(!ctrl.dispatchAction("delete_episode_marker", "Alpha:99").ok,
                "ctrl marker: rejects out-of-range marker digits");
    pp::require(ctrl.dispatchAction("delete_episode_marker", "Alpha:12").ok &&
                    store.listProfileEpisodeMarkers("Alpha").size() == 1u,
                "ctrl marker: delete_episode_marker removes ep12.dat");
    pp::require(!ctrl.dispatchAction("delete_episode_marker", "Alpha:12").ok,
                "ctrl marker: deleting already-removed marker fails cleanly");
    pp::require(!ctrl.dispatchAction("clear_episode_markers", "   ").ok,
                "ctrl marker: clear_episode_markers rejects whitespace name");
    pp::require(!ctrl.dispatchAction("clear_episode_markers", "MissingHunter").ok,
                "ctrl marker: clear_episode_markers fails for missing hunter");
    pp::require(ctrl.dispatchAction("clear_episode_markers", "Alpha").ok &&
                    store.listProfileEpisodeMarkers("Alpha").empty(),
                "ctrl marker: clear_episode_markers removes remaining markers");
    pp::require(!trace.entries().empty() &&
                    trace.entries().back().actionId == "clear_episode_markers" &&
                    trace.entries().back().ok,
                "ctrl marker: records trace entry for clear_episode_markers");
}

void testProfileBackupsAndControllerActions() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("profile_backups");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const SandboxProfileStore store(root);

    // Empty store returns empty backup list.
    pp::require(store.listProfileBackups().empty(), "pbuf: initially empty");
    pp::require(!store.profileBackupExists("snap1"), "pbuf: snap1 does not exist");
    pp::require(!store.backupProfile("Missing", "snap1"),
                "pbuf: backupProfile returns false for missing source");
    pp::require(!store.restoreProfileBackup("snap1", "Alpha"),
                "pbuf: restoreProfileBackup returns false for missing snapshot");
    pp::require(!store.deleteProfileBackup("snap1"),
                "pbuf: deleteProfileBackup returns false for missing snapshot");

    // Seed a rich hunter profile with trophies and episode markers.
    HunterProfileState alpha;
    alpha.name = "Alpha";
    alpha.credits = 1500;
    alpha.totalEarned = 2400;
    alpha.unlockedEpisode = {2, 1};
    alpha.ownedWeapons = {"TranqPistol", "Rifle308"};
    alpha.equippedWeaponId = "Rifle308";
    alpha.equippedWeaponIds = {"Rifle308", "TranqPistol"};
    alpha.completedMissions = {"Mission11"};
    TrophyRecord tr;
    tr.species = "Tyrannosaurus";
    tr.sex = "male";
    tr.weight = 6200;
    alpha.trophies.push_back(tr);
    saveProfileState(store, alpha, false);
    saveEpisodeProgress(store, alpha, "ABCDE");
    store.saveEpisodeMarker("Alpha", pp::EpisodeMarker{1, 1, "VWXYZ"});

    // Snapshot Alpha into snap1.
    pp::require(store.backupProfile("Alpha", "snap1"), "pbuf: backup Alpha -> snap1");
    pp::require(store.profileBackupExists("snap1"), "pbuf: snap1 exists");
    pp::require(store.listProfileBackups() == std::vector<std::string>{"snap1"},
                "pbuf: listProfileBackups contains snap1");

    // Mutate Alpha (add extra marker, spend credits, drop trophy).
    alpha.credits = 100;
    alpha.trophies.clear();
    saveProfileState(store, alpha, false);
    store.saveEpisodeMarker("Alpha", pp::EpisodeMarker{3, 1, "STALE"});
    pp::require(store.listProfileEpisodeMarkers("Alpha").size() == 3u,
                "pbuf: mutated Alpha has 3 episode markers");

    // Restore snap1 into a new hunter name Beta; verify hunter_name rewrite and markers.
    pp::require(store.restoreProfileBackup("snap1", "Beta", true),
                "pbuf: restore snap1 -> Beta");
    const auto beta = loadProfileState(store, "Beta");
    pp::require(beta.has_value() && beta->name == "Beta" && beta->credits == 1500 &&
                    beta->trophies.size() == 1u && beta->equippedWeaponId == "Rifle308",
                "pbuf: restored Beta matches snapshot");
    const auto betaMarkers = store.listProfileEpisodeMarkers("Beta");
    pp::require(betaMarkers == std::vector<std::string>{"ep11.dat", "ep21.dat"},
                "pbuf: restored Beta has snapshot episode markers");

    // overwriteExisting=false rejects existing destination.
    bool threwOverwrite = false;
    try {
        (void)store.restoreProfileBackup("snap1", "Beta", false);
    } catch (const std::exception&) {
        threwOverwrite = true;
    }
    pp::require(threwOverwrite, "pbuf: overwriteExisting=false rejects existing Beta");

    // Corrupt source refuses to create backup directory.
    store.createProfile("Corrupt");
    root.writeTextFileAtomic(root.resolveNested({"profiles", "Corrupt", kDinoPrefsFileName}),
                             "set broken_unterminated \"oops\n");
    bool threwCorrupt = false;
    try {
        (void)store.backupProfile("Corrupt", "bad_snap");
    } catch (const std::exception&) {
        threwCorrupt = true;
    }
    pp::require(threwCorrupt && !store.profileBackupExists("bad_snap"),
                "pbuf: corrupt source rejected without creating bad_snap");

    // Path traversal rejected on both hunter and snapshot names.
    bool threwTraversal = false;
    try {
        (void)store.backupProfile("Alpha", "../escape");
    } catch (const std::exception&) {
        threwTraversal = true;
    }
    pp::require(threwTraversal, "pbuf: traversal snapshot name rejected");

    // MenuController direct helpers + ProfileSelect dispatch shortcuts.
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);
    pp::require(ctrl.selectHunter("Alpha").ok, "ctrl pbuf: select Alpha");
    pp::require(ctrl.flow().transitionTo(ScreenId::ProfileSelect).ok,
                "ctrl pbuf: enter ProfileSelect");

    pp::require(!ctrl.dispatchAction("backup_hunter", "Alpha").ok,
                "ctrl pbuf: backup_hunter requires '=' payload");
    pp::require(ctrl.dispatchAction("backup_hunter", "Beta=snap2").ok,
                "ctrl pbuf: dispatch backup_hunter Beta=snap2");
    pp::require(store.profileBackupExists("snap2"), "ctrl pbuf: snap2 created");

    const auto vm = ctrl.buildProfileBackupsViewModel();
    pp::require(vm.screenKey == "profile_backups" && vm.rows.size() == 2u &&
                    vm.rows[0].id == "snap1" && vm.rows[1].id == "snap2",
                "ctrl pbuf: view model lists sorted backups");

    // Restoring snap1 over active hunter Alpha refreshes activeProfile in place
    // and removes the stale ep31.dat marker.
    pp::require(ctrl.dispatchAction("restore_hunter_backup", "snap1=Alpha").ok,
                "ctrl pbuf: dispatch restore_hunter_backup snap1=Alpha");
    pp::require(ctrl.currentScreen() == ScreenId::ProfileSelect,
                "ctrl pbuf: stays on ProfileSelect after active restore");
    pp::require(ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->credits == 1500 &&
                    ctrl.flow().activeProfile()->trophies.size() == 1u,
                "ctrl pbuf: active profile refreshed in place");
    const auto alphaMarkersAfter = store.listProfileEpisodeMarkers("Alpha");
    pp::require(alphaMarkersAfter == std::vector<std::string>{"ep11.dat", "ep21.dat"},
                "ctrl pbuf: stale ep31.dat marker removed on restore");

    pp::require(!ctrl.dispatchAction("restore_hunter_backup", "snap1").ok,
                "ctrl pbuf: restore_hunter_backup requires '=' payload");
    pp::require(ctrl.dispatchAction("delete_hunter_backup", "snap2").ok &&
                    !store.profileBackupExists("snap2"),
                "ctrl pbuf: delete_hunter_backup removes snap2");
    pp::require(!ctrl.dispatchAction("delete_hunter_backup", "snap2").ok,
                "ctrl pbuf: deleting missing snap2 fails cleanly");
    pp::require(ctrl.dispatchAction("clear_hunter_backups").ok &&
                    store.listProfileBackups().empty(),
                "ctrl pbuf: clear_hunter_backups removes remaining backups");
    pp::require(!trace.entries().empty() &&
                    trace.entries().back().actionId == "clear_hunter_backups" &&
                    trace.entries().back().ok,
                "ctrl pbuf: records trace entry for clear_hunter_backups");
}

void testProfileBackupCopyRenameAndDiff() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("profile_backup_ops");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const SandboxProfileStore store(root);

    // Missing source returns false.
    pp::require(!store.copyProfileBackup("missing", "dst"),
                "pbop: copyProfileBackup returns false for missing source");
    pp::require(!store.renameProfileBackup("missing", "dst"),
                "pbop: renameProfileBackup returns false for missing source");
    pp::require(!loadProfileBackupState(store, "missing").has_value(),
                "pbop: loadProfileBackupState returns nullopt for missing snapshot");
    pp::require(!store.loadProfileBackupDinoPrefs("missing").has_value(),
                "pbop: loadProfileBackupDinoPrefs returns nullopt for missing snapshot");
    pp::require(!store.loadProfileBackupTrophies("missing").has_value(),
                "pbop: loadProfileBackupTrophies returns nullopt for missing snapshot");
    pp::require(store.listProfileBackupEpisodeMarkers("missing").empty(),
                "pbop: listProfileBackupEpisodeMarkers returns empty for missing snapshot");

    // Seed a hunter with trophies and an episode marker, then snapshot it.
    HunterProfileState alpha;
    alpha.name = "Alpha";
    alpha.credits = 1200;
    alpha.totalEarned = 2100;
    alpha.unlockedEpisode = {2, 2};
    alpha.ownedWeapons = {"TranqPistol", "Rifle308"};
    alpha.equippedWeaponId = "Rifle308";
    alpha.equippedWeaponIds = {"Rifle308"};
    TrophyRecord tr;
    tr.species = "Raptor";
    tr.sex = "female";
    tr.weight = 140;
    alpha.trophies.push_back(tr);
    saveProfileStateAndEpisodeProgress(store, alpha, /*updateLastHunter=*/true, "ABCDE");
    pp::require(store.backupProfile("Alpha", "snap_orig"), "pbop: backup snap_orig");

    // Copy snapshot and verify contents + backup state loader.
    pp::require(store.copyProfileBackup("snap_orig", "snap_copy"),
                "pbop: copyProfileBackup succeeds");
    pp::require(store.profileBackupExists("snap_orig") &&
                    store.profileBackupExists("snap_copy"),
                "pbop: both original and copied snapshots exist");
    const auto loadedCopy = loadProfileBackupState(store, "snap_copy");
    pp::require(loadedCopy.has_value() && loadedCopy->credits == 1200 &&
                    loadedCopy->trophies.size() == 1u &&
                    loadedCopy->unlockedEpisode.baseEpisode == 2 &&
                    loadedCopy->unlockedEpisode.subEpisode == 2,
                "pbop: loadProfileBackupState matches original");
    pp::require(store.loadProfileBackupTrophies("snap_copy").has_value(),
                "pbop: loadProfileBackupTrophies succeeds");
    const auto copyMarkers = store.listProfileBackupEpisodeMarkers("snap_copy");
    pp::require(copyMarkers.size() == 1u && copyMarkers.front() == "ep22.dat",
                "pbop: copied backup retains ep22.dat");

    // Self-copy and self-rename validate and return true.
    pp::require(store.copyProfileBackup("snap_copy", "snap_copy"),
                "pbop: self-copy returns true");
    pp::require(store.renameProfileBackup("snap_copy", "snap_copy"),
                "pbop: self-rename returns true");

    // Renaming over an existing different backup throws.
    bool overwriteThrew = false;
    try {
        (void)store.renameProfileBackup("snap_copy", "snap_orig");
    } catch (const std::exception&) {
        overwriteThrew = true;
    }
    pp::require(overwriteThrew, "pbop: renameProfileBackup rejects existing destination");

    // Rename to a fresh snapshot name succeeds.
    pp::require(store.renameProfileBackup("snap_copy", "snap_renamed"),
                "pbop: renameProfileBackup succeeds");
    pp::require(!store.profileBackupExists("snap_copy") &&
                    store.profileBackupExists("snap_renamed"),
                "pbop: old name removed and new name present after rename");

    // Corrupt source backup rejects copy/rename.
    root.writeTextFileAtomic(
        root.resolveNested({kProfileBackupsDirName, "snap_corrupt", kDinoPrefsFileName}),
        "set unclosed \"quote\n");
    bool corruptCopyThrew = false;
    try {
        (void)store.copyProfileBackup("snap_corrupt", "snap_bad_dst");
    } catch (const std::exception&) {
        corruptCopyThrew = true;
    }
    pp::require(corruptCopyThrew && !store.profileBackupExists("snap_bad_dst"),
                "pbop: corrupt backup fails copy without creating destination");
    bool corruptRenameThrew = false;
    try {
        (void)store.renameProfileBackup("snap_corrupt", "snap_bad_dst2");
    } catch (const std::exception&) {
        corruptRenameThrew = true;
    }
    pp::require(corruptRenameThrew && !store.profileBackupExists("snap_bad_dst2"),
                "pbop: corrupt backup fails rename without moving directory");

    // Path traversal rejected.
    bool traversalThrew = false;
    try {
        (void)store.copyProfileBackup("../escape", "snap_x");
    } catch (const std::exception&) {
        traversalThrew = true;
    }
    pp::require(traversalThrew, "pbop: copyProfileBackup rejects path traversal");

    // Diff matching backup reports equal.
    const ProfileDiff eqDiff = diffProfileBackup(store, "Alpha", "snap_orig");
    pp::require(eqDiff.valid && eqDiff.equal, "pbop: diff against identical backup is equal");

    // Mutate live Alpha and diff against snap_orig.
    alpha.credits = 2500;
    alpha.ownedWeapons.insert("Shotgun");
    saveProfileState(store, alpha, /*updateLastHunter=*/true);
    const ProfileDiff changedDiff = diffProfileBackup(store, "Alpha", "snap_orig");
    pp::require(changedDiff.valid && !changedDiff.equal &&
                    changedDiff.creditsChanged &&
                    changedDiff.baseCredits == 2500 &&
                    changedDiff.otherCredits == 1200 &&
                    changedDiff.removedWeapons.size() == 1u &&
                    changedDiff.removedWeapons.front() == "Shotgun",
                "pbop: diffProfileBackup detects credits and weapon changes");

    // MenuController helpers, view model, and ProfileSelect dispatch actions.
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);
    pp::require(ctrl.selectHunter("Alpha").ok, "pbop ctrl: selectHunter Alpha");
    pp::require(ctrl.flow().transitionTo(ScreenId::ProfileSelect).ok,
                "pbop ctrl: transition to ProfileSelect");

    const ScreenViewModel diffVm = ctrl.buildProfileBackupDiffViewModel("Alpha", "snap_orig");
    pp::require(diffVm.screenKey == "profile_backup_diff" && !diffVm.rows.empty(),
                "pbop ctrl: buildProfileBackupDiffViewModel reports changes");

    const ScreenViewModel missingDiffVm =
        ctrl.buildProfileBackupDiffViewModel("Alpha", "no_such_snap");
    pp::require(missingDiffVm.screenKey == "profile_backup_diff" &&
                    !missingDiffVm.rows.empty() &&
                    missingDiffVm.rows.front().badge == "Error",
                "pbop ctrl: missing backup diff view model reports Error row");

    pp::require(ctrl.dispatchAction("copy_hunter_backup", "snap_orig=snap_via_dispatch").ok,
                "pbop ctrl: dispatch copy_hunter_backup succeeds");
    pp::require(store.profileBackupExists("snap_via_dispatch"),
                "pbop ctrl: copied snapshot exists on disk");

    pp::require(!ctrl.dispatchAction("copy_hunter_backup", "missing_eq").ok,
                "pbop ctrl: dispatch copy_hunter_backup rejects malformed payload");

    pp::require(ctrl.dispatchAction("rename_hunter_backup",
                                    "snap_via_dispatch=snap_renamed_dispatch").ok,
                "pbop ctrl: dispatch rename_hunter_backup succeeds");
    pp::require(!store.profileBackupExists("snap_via_dispatch") &&
                    store.profileBackupExists("snap_renamed_dispatch"),
                "pbop ctrl: renamed snapshot moved on disk");

    pp::require(!ctrl.dispatchAction("rename_hunter_backup", " =dst").ok,
                "pbop ctrl: dispatch rename_hunter_backup rejects whitespace source");

    pp::require(!trace.entries().empty() &&
                    trace.entries().back().actionId == "rename_hunter_backup" &&
                    !trace.entries().back().ok,
                "pbop ctrl: trace records failed rename_hunter_backup");
}

void testProfileBackupSummariesAndPairDiff() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("profile_backup_summaries_pair_diff");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    // 1) Missing backup summary returns exists=false, valid=false.
    const ProfileSummary missingSum = loadProfileBackupSummary(store, "no_such_snap");
    pp::require(!missingSum.exists && !missingSum.valid && !missingSum.error.empty(),
                "pbsum: missing snapshot reports exists=false valid=false");

    // 2) Path traversal rejected.
    bool threwTraversal = false;
    try {
        (void)loadProfileBackupSummary(store, "../escape");
    } catch (const std::exception&) {
        threwTraversal = true;
    }
    pp::require(threwTraversal, "pbsum: traversal rejected by loadProfileBackupSummary");

    // Seed two valid snapshots with distinct credits, weapons, trophies, and episode markers.
    HunterProfileState p;
    p.name = "Rex";
    p.credits = 1000;
    p.totalEarned = 1500;
    p.unlockedEpisode = EpisodeRank{1, 2};
    p.ownedWeapons.insert("Rifle1");
    p.equippedWeaponId = "Rifle1";
    p.equippedWeaponIds = {"Rifle1"};
    p.completedMissions.insert("Mission11");
    p.trophies.push_back(TrophyRecord{"Raptor", "male", 350, "cretaceous11.zon", "Mission11"});
    saveProfileStateAndEpisodeProgress(store, p, /*updateLastHunter=*/true, "ABCDE");
    pp::require(store.backupProfile("Rex", "snap_a"), "pbsum: backup snap_a");

    p.credits = 2200;
    p.totalEarned = 2700;
    p.unlockedEpisode = EpisodeRank{1, 3};
    p.ownedWeapons.insert("Shotgun2");
    p.completedMissions.insert("Mission12");
    p.trophies.push_back(TrophyRecord{"TRex", "female", 5200, "cretaceous12.zon", "Mission12"});
    saveProfileStateAndEpisodeProgress(store, p, /*updateLastHunter=*/true, "FGHIJ");
    pp::require(store.backupProfile("Rex", "snap_b"), "pbsum: backup snap_b");

    // Corrupt snapshot (invalid DinoPrefs.txt) should not abort listProfileBackupSummaries.
    const auto corruptDir = root.resolveNested({kProfileBackupsDirName, "snap_corrupt"});
    root.ensureDirectoryExists(corruptDir);
    root.writeTextFileAtomic(corruptDir / kDinoPrefsFileName, "set hunter_name \"broken\r\n");

    const ProfileSummary sumA = loadProfileBackupSummary(store, "snap_a");
    pp::require(sumA.exists && sumA.valid && sumA.hasDinoPrefs && sumA.hasTrophies &&
                    sumA.credits == 1000 && sumA.totalEarned == 1500 &&
                    sumA.trophyCount == 1u && sumA.completedMissionCount == 1u &&
                    sumA.episodeMarkerCount == 1u &&
                    sumA.equippedWeaponId == "Rifle1",
                "pbsum: valid snapshot summary fields match");

    const ProfileSummary sumCorrupt = loadProfileBackupSummary(store, "snap_corrupt");
    pp::require(sumCorrupt.exists && !sumCorrupt.valid && !sumCorrupt.error.empty(),
                "pbsum: corrupt DinoPrefs snapshot marked invalid");

    const auto allSums = listProfileBackupSummaries(store);
    pp::require(allSums.size() == 3u &&
                    allSums[0].name == "snap_a" && allSums[0].valid &&
                    allSums[1].name == "snap_b" && allSums[1].valid &&
                    allSums[2].name == "snap_corrupt" && !allSums[2].valid,
                "pbsum: listProfileBackupSummaries sorted and resilient");

    // Oversized trophies.txt snapshot check (> kMaxSaveInputBytes throws on read).
    const auto corruptTrophyDir = root.resolveNested({kProfileBackupsDirName, "snap_bad_trophy"});
    root.ensureDirectoryExists(corruptTrophyDir);
    {
        std::ofstream bigOut(corruptTrophyDir / kTrophiesFileName, std::ios::binary | std::ios::trunc);
        bigOut << std::string(pp::kMaxSaveInputBytes + 1u, 'T');
    }
    const ProfileSummary sumBadTrophy = loadProfileBackupSummary(store, "snap_bad_trophy");
    pp::require(sumBadTrophy.exists && !sumBadTrophy.valid && sumBadTrophy.hasTrophies,
                "pbsum: oversized trophies.txt snapshot marked invalid");

    // Corrupt ep*.dat snapshot check.
    const auto corruptEpDir = root.resolveNested({kProfileBackupsDirName, "snap_bad_ep"});
    root.ensureDirectoryExists(corruptEpDir);
    root.writeTextFileAtomic(corruptEpDir / "ep12.dat", "123!\r\n");
    const ProfileSummary sumBadEp = loadProfileBackupSummary(store, "snap_bad_ep");
    pp::require(sumBadEp.exists && !sumBadEp.valid && sumBadEp.episodeMarkerCount == 1u,
                "pbsum: corrupt ep*.dat snapshot marked invalid");

    // 3) Pair diff between two backup snapshots.
    const ProfileDiff eqDiff = diffProfileBackups(store, "snap_a", "snap_a");
    pp::require(eqDiff.valid && eqDiff.equal, "pbsum: self backup diff is equal");

    const ProfileDiff abDiff = diffProfileBackups(store, "snap_a", "snap_b");
    pp::require(abDiff.valid && !abDiff.equal &&
                    abDiff.creditsChanged && abDiff.baseCredits == 1000 && abDiff.otherCredits == 2200 &&
                    abDiff.totalEarnedChanged && abDiff.unlockedEpisodeChanged &&
                    abDiff.addedWeapons.size() == 1u && abDiff.addedWeapons[0] == "Shotgun2" &&
                    abDiff.addedMissions.size() == 1u && abDiff.addedMissions[0] == "Mission12" &&
                    abDiff.trophyCountChanged && abDiff.baseTrophyCount == 1u && abDiff.otherTrophyCount == 2u &&
                    abDiff.addedEpisodeMarkers.size() == 1u && abDiff.addedEpisodeMarkers[0] == "ep13.dat",
                "pbsum: diffProfileBackups captures all snapshot differences");

    const ProfileDiff missingBaseDiff = diffProfileBackups(store, "missing", "snap_a");
    pp::require(!missingBaseDiff.valid && !missingBaseDiff.equal && !missingBaseDiff.error.empty(),
                "pbsum: missing base snapshot diff fails cleanly");

    const ProfileDiff missingOtherDiff = diffProfileBackups(store, "snap_a", "missing");
    pp::require(!missingOtherDiff.valid && !missingOtherDiff.equal && !missingOtherDiff.error.empty(),
                "pbsum: missing other snapshot diff fails cleanly");

    // 4) MenuController view-model helpers.
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    const auto vmA = ctrl.buildProfileBackupSummaryViewModel("snap_a");
    pp::require(vmA.has_value() && vmA->screenKey == "profile_backup_summary" &&
                    vmA->title == "snap_a" && vmA->creditsBadge == "CREDIT: $1000",
                "pbsum ctrl: buildProfileBackupSummaryViewModel valid snapshot");

    pp::require(!ctrl.buildProfileBackupSummaryViewModel("   ").has_value() &&
                    !ctrl.buildProfileBackupSummaryViewModel("no_such_snap").has_value(),
                "pbsum ctrl: buildProfileBackupSummaryViewModel returns nullopt on blank/missing");

    const ScreenViewModel allVm = ctrl.buildProfileBackupSummariesViewModel();
    pp::require(allVm.screenKey == "profile_backup_summaries" &&
                    allVm.rows.size() == 5u &&
                    allVm.rows[0].badge == "Backup" &&
                    allVm.rows[4].badge == "Corrupt" &&
                    allVm.summaryLines.size() == 2u &&
                    allVm.summaryLines[1] == "Corrupt: 3",
                "pbsum ctrl: buildProfileBackupSummariesViewModel reports backups and corrupt count");

    const ScreenViewModel diffVm = ctrl.buildProfileBackupsDiffViewModel("snap_a", "snap_b");
    pp::require(diffVm.screenKey == "profile_backups_diff" && !diffVm.rows.empty(),
                "pbsum ctrl: buildProfileBackupsDiffViewModel reports changes");

    const ScreenViewModel errDiffVm = ctrl.buildProfileBackupsDiffViewModel("snap_a", "missing");
    pp::require(errDiffVm.screenKey == "profile_backups_diff" &&
                    !errDiffVm.rows.empty() && errDiffVm.rows.front().badge == "Error",
                "pbsum ctrl: missing pair diff view model reports Error row");
}

void testConfigBackupSummariesAndPairDiff() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("cfg_backup_sum_pair_diff");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    const CareerCatalog emptyCat =
        CareerCatalog::build(pp::MissionScript{}, pp::ProjectileScript{}, pp::EquipmentScript{}, nullptr);
    MenuController ctrl(store, emptyCat, nullptr, true);

    // Invalid / missing snapshot names return nullopt without throwing.
    pp::require(!ctrl.loadConfigBackupSummary("").has_value(), "cbsum: empty name -> nullopt");
    pp::require(!ctrl.loadConfigBackupSummary("   ").has_value(), "cbsum: whitespace name -> nullopt");
    pp::require(!ctrl.loadConfigBackupSummary("../escape").has_value(), "cbsum: traversal -> nullopt");
    pp::require(!ctrl.loadConfigBackupSummary("missing").has_value(), "cbsum: missing -> nullopt");
    pp::require(!ctrl.buildConfigBackupSummaryViewModel("missing").has_value(),
                "cbsum: summary view model missing -> nullopt");

    // Seed snap_a with comments, set, bind, and layout records.
    GameConfig cfgA;
    {
        pp::ScriptEntry commentEntry;
        commentEntry.kind = pp::ScriptKind::comment;
        commentEntry.comment = "-- snapshot A";
        cfgA.script.entries.push_back(std::move(commentEntry));
    }
    cfgA.setFov(90);
    cfgA.setHudEnabled(true);
    cfgA.setBind("W", "+forward");
    cfgA.setLayout("s", "screen:mainmenu", "mainmenu.scr");
    store.saveConfig(cfgA);
    pp::require(ctrl.backupConfig("snap_a").ok, "cbsum: save snap_a");

    // Seed snap_b with modified set, added bind, and changed layout.
    GameConfig cfgB = cfgA;
    cfgB.setFov(105);
    cfgB.setBind("SPACE", "+jump");
    cfgB.setLayout("h", "screen:mainmenu", "credits.scr");
    store.saveConfig(cfgB);
    pp::require(ctrl.backupConfig("snap_b").ok, "cbsum: save snap_b");

    // Copy snap_a to snap_a_copy for identical diff test.
    pp::require(ctrl.copyConfigBackup("snap_a", "snap_a_copy").ok, "cbsum: copy snap_a");

    // Create a corrupt (oversized) config backup directly in sandbox config_backups/.
    const auto corruptPath = root.resolveNested({kConfigBackupsDirName, "corrupt_big.cfg"});
    {
        std::ofstream out(corruptPath, std::ios::binary | std::ios::trunc);
        out << std::string(pp::kMaxSaveInputBytes + 1u, 'Z');
    }

    // loadConfigBackupSummary for valid and corrupt backups.
    const auto sumA = ctrl.loadConfigBackupSummary("snap_a");
    pp::require(sumA.has_value() && sumA->valid &&
                    sumA->name == "snap_a" &&
                    sumA->activeSettingCount == 2u &&
                    sumA->activeBindCount == 1u &&
                    sumA->activeLayoutCount == 1u &&
                    sumA->commentCount == 1u,
                "cbsum: snap_a summary counts match");

    const auto sumCorrupt = ctrl.loadConfigBackupSummary("corrupt_big");
    pp::require(sumCorrupt.has_value() && !sumCorrupt->valid &&
                    !sumCorrupt->error.empty(),
                "cbsum: corrupt backup summary reports valid=false with error");

    // buildConfigBackupSummaryViewModel for valid and corrupt backups.
    const auto vmA = ctrl.buildConfigBackupSummaryViewModel("snap_a");
    pp::require(vmA.has_value() &&
                    vmA->screenKey == "config_backup_summary" &&
                    vmA->title == "snap_a" &&
                    vmA->rows.size() == 4u &&
                    vmA->rows[0].value == "2" &&
                    vmA->rows[1].value == "1" &&
                    vmA->rows[2].value == "1" &&
                    vmA->rows[3].value == "1" &&
                    vmA->findAction("back") != nullptr,
                "cbsum: valid summary view model matches expected rows");

    const auto vmCorrupt = ctrl.buildConfigBackupSummaryViewModel("corrupt_big");
    pp::require(vmCorrupt.has_value() &&
                    vmCorrupt->screenKey == "config_backup_summary" &&
                    vmCorrupt->rows.size() == 1u &&
                    vmCorrupt->rows[0].badge == "Corrupt" &&
                    vmCorrupt->rows[0].locked,
                "cbsum: corrupt summary view model renders locked Corrupt row");

    // buildConfigBackupsDiffViewModel error/nullopt paths.
    pp::require(!ctrl.buildConfigBackupsDiffViewModel("", "snap_b").has_value(),
                "cbsum diff: blank base -> nullopt");
    pp::require(!ctrl.buildConfigBackupsDiffViewModel("snap_a", "   ").has_value(),
                "cbsum diff: whitespace other -> nullopt");
    pp::require(!ctrl.buildConfigBackupsDiffViewModel("../x", "snap_b").has_value(),
                "cbsum diff: traversal base -> nullopt");
    pp::require(!ctrl.buildConfigBackupsDiffViewModel("snap_a", "missing").has_value(),
                "cbsum diff: missing other -> nullopt");
    pp::require(!ctrl.buildConfigBackupsDiffViewModel("snap_a", "corrupt_big").has_value(),
                "cbsum diff: corrupt other -> nullopt");

    // Identical snapshots produce an empty/no-diff view model.
    const auto sameVm = ctrl.buildConfigBackupsDiffViewModel("snap_a", "snap_a_copy");
    pp::require(sameVm.has_value() && sameVm->rows.empty(),
                "cbsum diff: identical snapshots produce no diff rows");

    // Different snapshots report set, bind, and layout changes together.
    const auto diffVm = ctrl.buildConfigBackupsDiffViewModel("snap_a", "snap_b");
    pp::require(diffVm.has_value() &&
                    diffVm->title == "Config Backup Differences: snap_a vs snap_b" &&
                    diffVm->rows.size() == 3u,
                "cbsum diff: differing snapshots report set, bind, and layout changes");
}

void testConfigBackupListSummariesAndDefaultsDiff() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("cfg_backup_list_defaults");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    const CareerCatalog emptyCat =
        CareerCatalog::build(pp::MissionScript{}, pp::ProjectileScript{}, pp::EquipmentScript{}, nullptr);
    MenuController ctrl(store, emptyCat, nullptr, true);

    // Empty backup directory returns empty summaries list.
    pp::require(ctrl.listConfigBackupSummaries().empty(),
                "cblist: empty store returns empty summaries");

    // Seed a snapshot matching exact SettingsSnapshot defaults + kAuthenticLayouts.
    GameConfig defaultCfg;
    applySettingsSnapshot(defaultCfg, SettingsSnapshot{});
    for (const auto& entry : kAuthenticLayouts) {
        defaultCfg.setLayout(entry.mode, entry.target, entry.screenRef);
    }
    store.saveConfig(defaultCfg);
    pp::require(ctrl.backupConfig("defaults_snap").ok, "cblist: save defaults_snap");

    // Seed a customized snapshot differing in both set and layout entries.
    GameConfig customCfg = defaultCfg;
    customCfg.setFov(110);
    customCfg.setLayout("h", "screen:mainmenu", "credits.scr");
    store.saveConfig(customCfg);
    pp::require(ctrl.backupConfig("custom_snap").ok, "cblist: save custom_snap");

    // Seed a corrupt (oversized) config backup.
    const auto corruptPath = root.resolveNested({kConfigBackupsDirName, "bad_oversized.cfg"});
    {
        std::ofstream out(corruptPath, std::ios::binary | std::ios::trunc);
        out << std::string(pp::kMaxSaveInputBytes + 1u, 'Q');
    }

    // listConfigBackupSummaries returns sorted summaries including corrupt entry without throwing.
    const auto summaries = ctrl.listConfigBackupSummaries();
    pp::require(summaries.size() == 3u, "cblist: expected 3 backup summaries");
    pp::require(summaries[0].name == "bad_oversized" && !summaries[0].valid &&
                    !summaries[0].error.empty(),
                "cblist: corrupt backup flagged cleanly");
    pp::require(summaries[1].name == "custom_snap" && summaries[1].valid,
                "cblist: custom_snap valid");
    pp::require(summaries[2].name == "defaults_snap" && summaries[2].valid,
                "cblist: defaults_snap valid");

    // buildConfigBackupsViewModel delegates to listConfigBackupSummaries cleanly.
    const auto backupsVm = ctrl.buildConfigBackupsViewModel();
    pp::require(backupsVm.rows.size() == 3u && backupsVm.rows[0].badge == "Corrupt",
                "cblist: buildConfigBackupsViewModel reflects corrupt summary");

    // buildConfigBackupDefaultsDiffViewModel error/nullopt paths.
    pp::require(!ctrl.buildConfigBackupDefaultsDiffViewModel("").has_value(),
                "cbdef: empty -> nullopt");
    pp::require(!ctrl.buildConfigBackupDefaultsDiffViewModel("   ").has_value(),
                "cbdef: whitespace -> nullopt");
    pp::require(!ctrl.buildConfigBackupDefaultsDiffViewModel("../escape").has_value(),
                "cbdef: traversal -> nullopt");
    pp::require(!ctrl.buildConfigBackupDefaultsDiffViewModel("missing").has_value(),
                "cbdef: missing -> nullopt");
    pp::require(!ctrl.buildConfigBackupDefaultsDiffViewModel("bad_oversized").has_value(),
                "cbdef: corrupt -> nullopt");

    // defaults_snap produces zero differences against defaults.
    const auto sameDefVm = ctrl.buildConfigBackupDefaultsDiffViewModel("defaults_snap");
    pp::require(sameDefVm.has_value() &&
                    sameDefVm->title == "Config Backup Differences From Defaults: defaults_snap" &&
                    sameDefVm->rows.empty(),
                "cbdef: defaults_snap matches defaults with zero diff rows");

    // custom_snap reports both the cl_fov set diff and the screen:mainmenu layout diff.
    const auto customDefVm = ctrl.buildConfigBackupDefaultsDiffViewModel("custom_snap");
    pp::require(customDefVm.has_value() &&
                    customDefVm->title == "Config Backup Differences From Defaults: custom_snap" &&
                    customDefVm->rows.size() == 2u,
                "cbdef: custom_snap reports expected set and layout diffs from defaults");

    // Verify formatConfigDefaultsDiffViewModel directly on defaultCfg matches buildConfigDefaultsDiffViewModel.
    const auto directDefVm = MenuController::formatConfigDefaultsDiffViewModel(defaultCfg);
    pp::require(directDefVm.rows.empty(), "cbdef: direct static helper returns zero rows on defaults");
}

void testConfigSummaryAndToggleSettingBoolAction() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("cfg_summary_toggle_bool");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    // 1) Missing config.cfg yields a valid summary with zero counts.
    const auto emptyInfo = ctrl.loadConfigSummary();
    pp::require(emptyInfo.valid && emptyInfo.name == "config.cfg" &&
                    emptyInfo.activeSettingCount == 0u &&
                    emptyInfo.activeBindCount == 0u &&
                    emptyInfo.activeLayoutCount == 0u &&
                    emptyInfo.commentCount == 0u,
                "cfgsum: missing config.cfg reports valid empty summary");
    const auto emptyVm = ctrl.buildConfigSummaryViewModel();
    pp::require(emptyVm.screenKey == "config_summary" &&
                    emptyVm.title == "Config Summary" &&
                    emptyVm.summaryLines.size() == 2u &&
                    emptyVm.summaryLines[0] == "File: config.cfg" &&
                    emptyVm.summaryLines[1] == "Status: Valid" &&
                    emptyVm.findRow("active_settings") != nullptr &&
                    emptyVm.findRow("active_settings")->value == "0" &&
                    emptyVm.findRow("comments") == nullptr &&
                    emptyVm.findAction("back") != nullptr,
                "cfgsum: empty view model has expected fields and omits comments row");

    // 2) Populate config.cfg with settings, binds, layouts, and a comment.
    {
        GameConfig cfg;
        pp::ScriptEntry comment;
        comment.kind = pp::ScriptKind::comment;
        comment.comment = "-- header comment";
        cfg.script.entries.push_back(std::move(comment));
        cfg.setFov(80);
        cfg.setBind("r", "reload");
        cfg.setLayout("s", "screen:mainmenu", "mainmenu.scr");
        store.saveConfig(cfg);
    }
    const auto popVm = ctrl.buildConfigSummaryViewModel("Live Config");
    pp::require(popVm.title == "Live Config" &&
                    popVm.summaryLines[1] == "Status: Valid" &&
                    popVm.findRow("active_settings")->value == "1" &&
                    popVm.findRow("active_binds")->value == "1" &&
                    popVm.findRow("active_layouts")->value == "1" &&
                    popVm.findRow("comments") != nullptr &&
                    popVm.findRow("comments")->value == "1",
                "cfgsum: populated config reports accurate counts including comments");

    // 3) toggle_setting_bool dispatchAction reaches toggleSettingBool for arbitrary keys.
    pp::require(ctrl.currentScreen() == ScreenId::MainMenu, "tbool: starts on MainMenu");
    pp::require(!ctrl.dispatchAction("toggle_setting_bool", "   ").ok,
                "tbool: whitespace key rejected");
    pp::require(ctrl.dispatchAction("toggle_setting_bool", "custom_flag").ok,
                "tbool: absent key toggles to 1");
    pp::require(getLastSetInt(store.loadConfig().script, "custom_flag") == 1,
                "tbool: custom_flag persisted as 1");
    pp::require(ctrl.dispatchAction("toggle_setting_bool", "custom_flag").ok,
                "tbool: 1 toggles to 0");
    pp::require(getLastSetInt(store.loadConfig().script, "custom_flag") == 0,
                "tbool: custom_flag persisted as 0");
    pp::require(ctrl.dispatchAction("toggle_setting_bool", "custom_flag").ok,
                "tbool: 0 toggles back to 1");
    pp::require(getLastSetInt(store.loadConfig().script, "custom_flag") == 1,
                "tbool: custom_flag persisted back as 1");

    // Verified typed toggle_setting continues to work unchanged.
    pp::require(ctrl.dispatchAction("toggle_setting", "cl_hud").ok,
                "tbool: verified toggle_setting still succeeds");

    // 4) Backup summary view model still works via shared formatConfigSummaryViewModel.
    pp::require(ctrl.backupConfig("snap_ok").ok, "cfgsum: backupConfig snap_ok");
    const auto backupVm = ctrl.buildConfigBackupSummaryViewModel("snap_ok");
    pp::require(backupVm.has_value() &&
                    backupVm->screenKey == "config_backup_summary" &&
                    backupVm->title == "snap_ok" &&
                    backupVm->summaryLines[0] == "Backup: snap_ok.cfg" &&
                    backupVm->summaryLines[1] == "Status: Valid",
                "cfgsum: backup summary view model preserves exact fields");

    // 5) Corrupt oversized live config.cfg produces non-throwing Corrupt summary.
    {
        const auto cfgPath = root.resolveChild(kConfigFileName);
        std::ofstream out(cfgPath, std::ios::binary | std::ios::trunc);
        const std::string filler(pp::kMaxSaveInputBytes + 64u, 'z');
        out.write(filler.data(), static_cast<std::streamsize>(filler.size()));
    }
    const auto badInfo = ctrl.loadConfigSummary();
    pp::require(!badInfo.valid && !badInfo.error.empty(),
                "cfgsum: oversized config.cfg reports valid=false");
    const auto badVm = ctrl.buildConfigSummaryViewModel();
    pp::require(badVm.summaryLines[1] == "Status: Corrupt" &&
                    badVm.findRow("error") != nullptr &&
                    badVm.findRow("error")->title == "Corrupt config" &&
                    badVm.findRow("error")->badge == "Corrupt" &&
                    badVm.findRow("error")->locked,
                "cfgsum: corrupt live config renders locked Corrupt config row");
}

void testProfileSummaryLoadersAndActiveSummary() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("profile_summary_loaders");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // 1) No active profile and invalid/missing loadProfileSummary / loadProfileBackupState.
    pp::require(!ctrl.buildActiveProfileSummaryViewModel().has_value(),
                "profsum: no active profile returns nullopt");
    pp::require(!ctrl.loadProfileSummary("").has_value(),
                "profsum: empty name returns nullopt");
    pp::require(!ctrl.loadProfileSummary("   ").has_value(),
                "profsum: whitespace name returns nullopt");
    pp::require(!ctrl.loadProfileSummary("../escape").has_value(),
                "profsum: invalid component returns nullopt");
    pp::require(!ctrl.loadProfileSummary("MissingHunter").has_value(),
                "profsum: missing profile returns nullopt");
    pp::require(!ctrl.loadProfileBackupState("").has_value(),
                "profsum: empty backup name returns nullopt");
    pp::require(!ctrl.loadProfileBackupState("   ").has_value(),
                "profsum: whitespace backup name returns nullopt");
    pp::require(!ctrl.loadProfileBackupState("missing_snap").has_value(),
                "profsum: missing backup returns nullopt");

    // 2) Create a hunter, save an episode marker, and create a backup snapshot.
    pp::require(ctrl.createHunter("Rex", true).ok, "profsum: create Rex");
    ctrl.flow().activeProfile()->credits = 420;
    ctrl.flow().activeProfile()->totalEarned = 900;
    ctrl.flow().activeProfile()->equippedWeaponId = "rifle";
    saveProfileStateAndEpisodeProgress(store, *ctrl.flow().activeProfile(), "ABCDE");
    pp::require(ctrl.backupHunter("Rex", "snap_rex").ok, "profsum: backup Rex");

    // 3) loadProfileSummary matches buildProfileSummaryViewModel and active summary.
    const auto rexSum = ctrl.loadProfileSummary("Rex");
    pp::require(rexSum.has_value() && rexSum->valid && rexSum->exists &&
                    rexSum->credits == 420 && rexSum->totalEarned == 900 &&
                    rexSum->episodeMarkerCount == 1u &&
                    rexSum->equippedWeaponId == "rifle",
                "profsum: loadProfileSummary returns disk counts and weapon");
    const auto rexVm = ctrl.buildProfileSummaryViewModel("Rex");
    const auto activeVm = ctrl.buildActiveProfileSummaryViewModel();
    pp::require(rexVm.has_value() && activeVm.has_value() &&
                    rexVm->title == "Rex" && activeVm->title == "Rex" &&
                    activeVm->creditsBadge == formatCreditsBadge(420) &&
                    activeVm->findRow("DinoPrefs.txt") != nullptr &&
                    activeVm->findRow("DinoPrefs.txt")->value == "Present",
                "profsum: active summary uses disk summary when present");

    // 4) loadProfileBackupState loads full state from backup snapshot.
    const auto snapState = ctrl.loadProfileBackupState("snap_rex");
    pp::require(snapState.has_value() && snapState->name == "Rex" &&
                    snapState->credits == 420 && snapState->totalEarned == 900 &&
                    snapState->equippedWeaponId == "rifle",
                "profsum: loadProfileBackupState returns saved HunterProfileState");

    // 5) Shared row formatting via buildProfileSummariesViewModel / buildProfileBackupSummariesViewModel.
    const auto listVm = ctrl.buildProfileSummariesViewModel();
    pp::require(listVm.rows.size() == 1u && listVm.rows[0].badge == "Active" &&
                    listVm.rows[0].value == "OK",
                "profsum: profile summaries row carries Active badge and OK value");
    const auto backupListVm = ctrl.buildProfileBackupSummariesViewModel();
    pp::require(backupListVm.rows.size() == 1u && backupListVm.rows[0].badge == "Backup" &&
                    backupListVm.rows[0].value == "OK",
                "profsum: backup summaries row carries Backup badge and OK value");

    // 6) In-memory fallback when active profile is not on disk.
    HunterProfileState memOnly;
    memOnly.name = "MemOnly";
    memOnly.credits = 150;
    memOnly.totalEarned = 300;
    memOnly.equippedWeaponId = "bow";
    pp::require(ctrl.flow().selectProfile(std::move(memOnly)).ok,
                "profsum: select in-memory-only profile");
    const auto memVm = ctrl.buildActiveProfileSummaryViewModel();
    pp::require(memVm.has_value() && memVm->title == "MemOnly" &&
                    memVm->creditsBadge == formatCreditsBadge(150) &&
                    memVm->findRow("DinoPrefs.txt") != nullptr &&
                    memVm->findRow("DinoPrefs.txt")->value == "Missing",
                "profsum: active summary falls back to in-memory state when missing on disk");

    // 7) Corrupt DinoPrefs.txt in backup produces nullopt from loadProfileBackupState
    //    and non-throwing Corrupt row in backup summaries.
    {
        const auto badPrefs =
            root.resolveNested({kProfileBackupsDirName, "snap_rex", kDinoPrefsFileName});
        std::ofstream out(badPrefs, std::ios::binary | std::ios::trunc);
        const std::string filler(pp::kMaxSaveInputBytes + 64u, 'x');
        out.write(filler.data(), static_cast<std::streamsize>(filler.size()));
    }
    pp::require(!ctrl.loadProfileBackupState("snap_rex").has_value(),
                "profsum: corrupt backup returns nullopt from loadProfileBackupState");
    const auto badBackupListVm = ctrl.buildProfileBackupSummariesViewModel();
    pp::require(badBackupListVm.rows.size() == 1u &&
                    badBackupListVm.rows[0].badge == "Corrupt" &&
                    badBackupListVm.summaryLines.size() == 2u &&
                    badBackupListVm.summaryLines[1] == "Corrupt: 1",
                "profsum: corrupt backup row flagged via shared formatProfileSummaryRow");
}

void testActiveDiffAndBackupLoaders() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("active_diff_and_backup_loaders");
    const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog emptyCat;
    MenuController ctrl(store, emptyCat);

    // 1) No active profile: active diff helpers return invalid / nullopt.
    pp::require(!ctrl.loadProfileState("   ").has_value() &&
                    !ctrl.loadProfileState("Missing").has_value(),
                "activediff: invalid/missing loadProfileState returns nullopt");
    const auto noActiveDiff = ctrl.diffActiveHunter("Missing");
    pp::require(!noActiveDiff.valid &&
                    noActiveDiff.error.find("no active hunter profile") != std::string::npos,
                "activediff: diffActiveHunter without active profile fails cleanly");
    const auto noActiveBackupDiff = ctrl.diffActiveHunterBackup("snap1");
    pp::require(!noActiveBackupDiff.valid &&
                    noActiveBackupDiff.error.find("no active hunter profile") != std::string::npos,
                "activediff: diffActiveHunterBackup without active profile fails cleanly");
    pp::require(!ctrl.buildActiveProfileDiffViewModel("Missing").has_value() &&
                    !ctrl.buildActiveProfileBackupDiffViewModel("snap1").has_value(),
                "activediff: active diff VMs return nullopt without active profile");

    // 2) Seed two profiles and a backup snapshot of Alpha.
    HunterProfileState alpha;
    alpha.name = "Alpha";
    alpha.credits = 500;
    alpha.totalEarned = 750;
    alpha.unlockedEpisode = EpisodeRank{1, 2};
    alpha.equippedWeaponId = "Rifle";
    alpha.ownedWeapons.insert("Rifle");
    saveProfileState(store, alpha, true);

    HunterProfileState beta = alpha;
    beta.name = "Beta";
    beta.credits = 900;
    beta.totalEarned = 1200;
    beta.unlockedEpisode = EpisodeRank{2, 1};
    saveProfileState(store, beta, true);

    pp::require(ctrl.backupHunter("Alpha", "alpha_snap").ok,
                "activediff: backup Alpha");

    // loadProfileState returns valid state for Alpha.
    const auto loadedAlpha = ctrl.loadProfileState("Alpha");
    pp::require(loadedAlpha.has_value() &&
                    loadedAlpha->name == "Alpha" &&
                    loadedAlpha->credits == 500 &&
                    loadedAlpha->equippedWeaponId == "Rifle",
                "activediff: loadProfileState returns Alpha");

    // Select Alpha and compare against itself, Beta, and its backup.
    pp::require(ctrl.selectHunter("Alpha").ok, "activediff: select Alpha");

    const auto selfDiff = ctrl.diffActiveHunter("Alpha");
    pp::require(selfDiff.valid && selfDiff.equal,
                "activediff: active Alpha equals disk Alpha");

    const auto vsBetaVm = ctrl.buildActiveProfileDiffViewModel("Beta", "Active vs Beta");
    pp::require(vsBetaVm.has_value() &&
                    vsBetaVm->screenKey == "profile_diff" &&
                    vsBetaVm->title == "Active vs Beta" &&
                    !vsBetaVm->rows.empty(),
                "activediff: active Alpha vs Beta VM populated");

    const auto vsSnapEqual = ctrl.diffActiveHunterBackup("alpha_snap");
    pp::require(vsSnapEqual.valid && vsSnapEqual.equal,
                "activediff: active Alpha matches backup before mutation");

    // Mutate persisted Alpha and verify active backup diff reports the change.
    alpha.credits = 1500;
    saveProfileState(store, alpha, false);
    const auto vsSnapChangedVm = ctrl.buildActiveProfileBackupDiffViewModel("alpha_snap");
    pp::require(vsSnapChangedVm.has_value() &&
                    vsSnapChangedVm->screenKey == "profile_backup_diff" &&
                    !vsSnapChangedVm->rows.empty(),
                "activediff: active Alpha vs backup VM detects credits change");

    // Corrupt Alpha's DinoPrefs.txt -> loadProfileState returns nullopt cleanly.
    {
        const auto badPrefs =
            root.resolveNested({"profiles", "Alpha", kDinoPrefsFileName});
        std::ofstream out(badPrefs, std::ios::binary | std::ios::trunc);
        const std::string filler(pp::kMaxSaveInputBytes + 64u, 'z');
        out.write(filler.data(), static_cast<std::streamsize>(filler.size()));
    }
    pp::require(!ctrl.loadProfileState("Alpha").has_value(),
                "activediff: corrupt DinoPrefs returns nullopt from loadProfileState");

    // 3) loadConfigBackup() and refactored config backup diff VMs.
    pp::require(!ctrl.loadConfigBackup("   ").has_value() &&
                    !ctrl.loadConfigBackup("missing_cfg").has_value(),
                "cfgload: invalid/missing loadConfigBackup returns nullopt");

    auto cfg = store.loadConfig();
    cfg.setFov(95);
    store.saveConfig(cfg);
    pp::require(ctrl.backupConfig("base_cfg").ok, "cfgload: backup base_cfg");

    cfg.setFov(110);
    store.saveConfig(cfg);
    pp::require(ctrl.backupConfig("alt_cfg").ok, "cfgload: backup alt_cfg");

    const auto loadedBase = ctrl.loadConfigBackup("base_cfg");
    pp::require(loadedBase.has_value() && loadedBase->fov() == 95,
                "cfgload: loadConfigBackup reads base_cfg");

    pp::require(ctrl.buildConfigBackupDiffViewModel("base_cfg").has_value(),
                "cfgload: buildConfigBackupDiffViewModel works via loadConfigBackup");
    pp::require(ctrl.buildConfigBackupsDiffViewModel("base_cfg", "alt_cfg").has_value(),
                "cfgload: buildConfigBackupsDiffViewModel works via loadConfigBackup");
    pp::require(ctrl.buildConfigBackupDefaultsDiffViewModel("base_cfg").has_value(),
                "cfgload: buildConfigBackupDefaultsDiffViewModel works via loadConfigBackup");

    // Oversized corrupt config backup returns nullopt from loadConfigBackup and diff VMs.
    {
        const auto badCfg = root.resolveNested({kConfigBackupsDirName, "bad_cfg.cfg"});
        std::ofstream out(badCfg, std::ios::binary | std::ios::trunc);
        const std::string filler(pp::kMaxSaveInputBytes + 64u, 'c');
        out.write(filler.data(), static_cast<std::streamsize>(filler.size()));
    }
    pp::require(!ctrl.loadConfigBackup("bad_cfg").has_value() &&
                    !ctrl.buildConfigBackupDiffViewModel("bad_cfg").has_value() &&
                    !ctrl.buildConfigBackupsDiffViewModel("base_cfg", "bad_cfg").has_value() &&
                    !ctrl.buildConfigBackupDefaultsDiffViewModel("bad_cfg").has_value(),
                "cfgload: corrupt config backup returns nullopt cleanly");
}

void testActiveUnsavedDiffAndLoadConfig() {
    using namespace pp::profile;
    using namespace pp::ui;

    CareerCatalog catalog;
    StoreItem rifle;
    rifle.kind = StoreItem::Kind::Weapon;
    rifle.id = "Rifle308";
    rifle.displayName = ".308 Rifle";
    rifle.price = 100;
    rifle.baseEpisode = 1;
    rifle.subEpisode = 1;
    catalog.weapons.push_back(rifle);

    ScopedTempDir tmp("active_unsaved_and_load_cfg");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const SandboxProfileStore store(root);
    MenuController ctrl(store, catalog);

    // No active profile: diff reports invalid, bool helper is false, VM is nullopt.
    const auto noActiveDiff = ctrl.diffActiveHunterWithDisk();
    pp::require(!noActiveDiff.valid && noActiveDiff.error == "no active hunter profile",
                "unsaved: no active profile returns invalid diff");
    pp::require(!ctrl.hasActiveProfileUnsavedChanges(),
                "unsaved: no active profile reports no unsaved changes");
    pp::require(!ctrl.buildActiveProfileUnsavedDiffViewModel().has_value(),
                "unsaved: no active profile VM is nullopt");

    // Clean newly-created hunter matches on-disk snapshot.
    pp::require(ctrl.createHunter("UnsavedHunter").ok, "unsaved: create hunter");
    const auto cleanDiff = ctrl.diffActiveHunterWithDisk();
    pp::require(cleanDiff.valid && cleanDiff.equal,
                "unsaved: freshly saved hunter equals disk");
    pp::require(!ctrl.hasActiveProfileUnsavedChanges(),
                "unsaved: clean hunter has no unsaved changes");
    const auto cleanVm = ctrl.buildActiveProfileUnsavedDiffViewModel();
    pp::require(cleanVm.has_value() && cleanVm->screenKey == "active_profile_unsaved_diff",
                "unsaved: clean VM created with expected screenKey");

    // In-memory purchase without saving makes active profile diverge from disk.
    pp::require(ctrl.flow().purchaseItem(catalog, StoreItem::Kind::Weapon, "Rifle308").ok,
                "unsaved: in-memory purchase");
    const auto dirtyDiff = ctrl.diffActiveHunterWithDisk();
    pp::require(dirtyDiff.valid && !dirtyDiff.equal && dirtyDiff.creditsChanged &&
                    dirtyDiff.addedWeapons.size() == 1u &&
                    dirtyDiff.addedWeapons[0] == "Rifle308",
                "unsaved: dirty diff reports credit and weapon delta");
    pp::require(ctrl.hasActiveProfileUnsavedChanges(),
                "unsaved: dirty hunter reports unsaved changes");
    const auto dirtyVm = ctrl.buildActiveProfileUnsavedDiffViewModel();
    pp::require(dirtyVm.has_value() && !dirtyVm->rows.empty(),
                "unsaved: dirty VM contains diff rows");

    // Deleted on-disk profile reports invalid diff rather than throwing.
    pp::require(store.deleteProfile("UnsavedHunter"), "unsaved: delete on-disk profile");
    const auto missingDiff = ctrl.diffActiveHunterWithDisk();
    pp::require(!missingDiff.valid &&
                    missingDiff.error.find("not found on disk") != std::string::npos,
                "unsaved: missing on-disk profile returns clean error");
    pp::require(!ctrl.hasActiveProfileUnsavedChanges(),
                "unsaved: missing on-disk profile returns false for hasUnsavedChanges");

    // loadConfig() succeeds on missing and valid config.cfg.
    const auto emptyCfg = ctrl.loadConfig();
    pp::require(emptyCfg.has_value(), "loadcfg: missing config.cfg returns empty config");

    GameConfig cfg;
    cfg.setFov(102);
    cfg.setLayout("s", "screen:mainmenu", "mainmenu.scr");
    store.saveConfig(cfg);
    const auto loadedCfg = ctrl.loadConfig();
    pp::require(loadedCfg.has_value() && loadedCfg->fov() == 102,
                "loadcfg: valid config.cfg loaded");

    GameConfig other;
    other.setFov(90);
    pp::require(!ctrl.diffSettingsWithConfig(other).empty(),
                "loadcfg: diffSettingsWithConfig uses loadConfig()");
    pp::require(!ctrl.diffSettingsWithDefaults().empty(),
                "loadcfg: diffSettingsWithDefaults uses loadConfig()");
    pp::require(ctrl.diffBindsWithConfig(other).empty(),
                "loadcfg: diffBindsWithConfig uses loadConfig()");
    pp::require(!ctrl.diffLayoutsWithConfig(other).empty(),
                "loadcfg: diffLayoutsWithConfig uses loadConfig()");
    pp::require(!ctrl.diffLayoutsWithDefaults().empty(),
                "loadcfg: diffLayoutsWithDefaults uses loadConfig()");
    pp::require(!ctrl.buildConfigDefaultsDiffViewModel().rows.empty(),
                "loadcfg: buildConfigDefaultsDiffViewModel uses loadConfig()");

    // Corrupt oversized config.cfg returns nullopt cleanly and diff helpers fall back.
    {
        const auto cfgPath = root.resolveChild(kConfigFileName);
        std::ofstream out(cfgPath, std::ios::binary | std::ios::trunc);
        const std::string filler(pp::kMaxSaveInputBytes + 64u, 'x');
        out.write(filler.data(), static_cast<std::streamsize>(filler.size()));
    }
    pp::require(!ctrl.loadConfig().has_value(),
                "loadcfg: corrupt config.cfg returns nullopt");
    pp::require(!ctrl.diffSettingsWithConfig(other).empty(),
                "loadcfg: diffSettingsWithConfig falls back on corrupt config.cfg");
    pp::require(!ctrl.buildConfigDefaultsDiffViewModel().rows.empty(),
                "loadcfg: buildConfigDefaultsDiffViewModel falls back on corrupt config.cfg");
}

void testActiveSaveReloadAndBackupActions() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::MenuController;
    using pp::ui::ScreenFlowTrace;
    using pp::ui::ScreenId;
    using pp::ui::StoreItem;

    ScopedTempDir tmp("active_save_reload_backup");
    const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
    const SandboxProfileStore store(root);
    CareerCatalog catalog;
    StoreItem rifle;
    rifle.kind = StoreItem::Kind::Weapon;
    rifle.id = "TrankProj";
    rifle.displayName = "Tranq Rifle";
    rifle.price = 100;
    rifle.baseEpisode = 1;
    rifle.subEpisode = 1;
    catalog.weapons.push_back(rifle);

    ScreenFlowTrace trace;
    MenuController ctrl(store, catalog);
    ctrl.setFlowTrace(&trace);

    // No active profile: all four helpers fail cleanly and record trace entries.
    pp::require(!ctrl.saveActiveHunter().ok,
                "activeops: saveActiveHunter fails without active profile");
    pp::require(!ctrl.reloadActiveHunter().ok,
                "activeops: reloadActiveHunter fails without active profile");
    pp::require(!ctrl.backupActiveHunter("snap0").ok,
                "activeops: backupActiveHunter fails without active profile");
    pp::require(!ctrl.restoreActiveHunterBackup("snap0").ok,
                "activeops: restoreActiveHunterBackup fails without active profile");

    pp::require(ctrl.flow().transitionTo(ScreenId::ProfileSelect).ok,
                "activeops: enter ProfileSelect");
    pp::require(ctrl.createHunter("ActiveOne", true).ok,
                "activeops: createHunter ActiveOne");
    pp::require(!ctrl.hasActiveProfileUnsavedChanges(),
                "activeops: clean after create");

    // Mutate in memory and persist via dispatchAction("save_active_hunter").
    const auto initialCredits = ctrl.flow().activeProfile()->credits;
    ctrl.flow().activeProfile()->credits = initialCredits + 250;
    pp::require(ctrl.flow().purchaseItem(catalog, StoreItem::Kind::Weapon, "TrankProj").ok,
                "activeops: purchase TrankProj in memory");
    pp::require(ctrl.hasActiveProfileUnsavedChanges(),
                "activeops: dirty before save_active_hunter");
    pp::require(ctrl.dispatchAction("save_active_hunter").ok,
                "activeops: dispatch save_active_hunter");
    pp::require(!ctrl.hasActiveProfileUnsavedChanges(),
                "activeops: clean after save_active_hunter");
    const auto savedCredits = ctrl.flow().activeProfile()->credits;

    // Backup active profile via dispatchAction("backup_active_hunter").
    pp::require(ctrl.dispatchAction("backup_active_hunter", "snap1").ok,
                "activeops: dispatch backup_active_hunter");
    pp::require(store.profileBackupExists("snap1"),
                "activeops: backup snap1 exists");

    // Mutate in memory and discard via dispatchAction("reload_active_hunter").
    ctrl.flow().activeProfile()->credits = savedCredits + 999;
    pp::require(ctrl.hasActiveProfileUnsavedChanges(),
                "activeops: dirty before reload_active_hunter");
    pp::require(ctrl.dispatchAction("reload_active_hunter").ok,
                "activeops: dispatch reload_active_hunter");
    pp::require(!ctrl.hasActiveProfileUnsavedChanges(),
                "activeops: clean after reload_active_hunter");
    pp::require(ctrl.flow().activeProfile()->credits == savedCredits,
                "activeops: credits reverted on reload_active_hunter");
    pp::require(ctrl.currentScreen() == ScreenId::ProfileSelect,
                "activeops: reload_active_hunter preserves currentScreen");

    // Mutate, save, then restore snap1 over active profile via dispatchAction.
    ctrl.flow().activeProfile()->credits = savedCredits + 500;
    pp::require(ctrl.saveActiveHunter().ok, "activeops: save modified state");
    pp::require(ctrl.dispatchAction("restore_active_hunter_backup", "snap1").ok,
                "activeops: dispatch restore_active_hunter_backup");
    pp::require(ctrl.flow().activeProfile()->credits == savedCredits,
                "activeops: credits restored from snap1");
    pp::require(!ctrl.hasActiveProfileUnsavedChanges(),
                "activeops: clean after restore_active_hunter_backup");

    // Deleted on disk: reloadActiveHunter fails cleanly.
    pp::require(store.deleteProfile("ActiveOne"), "activeops: delete ActiveOne on disk");
    pp::require(!ctrl.reloadActiveHunter().ok,
                "activeops: reloadActiveHunter fails when deleted on disk");
    pp::require(trace.failureCount() >= 5u,
                "activeops: failures recorded in flow trace");
}

void testActiveHunterManagementActions() {
    using namespace pp::ui;

    ScopedTempDir tmp("active_mgmt_actions");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    pp::profile::SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog, nullptr, false);
    ScreenFlowTrace trace;
    ctrl.setFlowTrace(&trace);

    pp::require(ctrl.dispatchAction("profiles").ok &&
                    ctrl.currentScreen() == ScreenId::ProfileSelect,
                "activemgmt: enter ProfileSelect");

    // Without an active profile, all active-hunter management helpers fail cleanly.
    pp::require(!ctrl.copyActiveHunter("Clone").ok,
                "activemgmt: copyActiveHunter fails with no active");
    pp::require(!ctrl.renameActiveHunter("Renamed").ok,
                "activemgmt: renameActiveHunter fails with no active");
    pp::require(!ctrl.requestDeleteActiveHunter().ok,
                "activemgmt: requestDeleteActiveHunter fails with no active");
    pp::require(!ctrl.deleteActiveHunterEpisodeMarker(1, 2).ok,
                "activemgmt: deleteActiveHunterEpisodeMarker fails with no active");
    pp::require(!ctrl.clearActiveHunterEpisodeMarkers().ok,
                "activemgmt: clearActiveHunterEpisodeMarkers fails with no active");
    pp::require(!ctrl.dispatchAction("copy_active_hunter", "Clone").ok,
                "activemgmt: dispatch copy_active_hunter fails with no active");
    pp::require(!ctrl.dispatchAction("rename_active_hunter", "Renamed").ok,
                "activemgmt: dispatch rename_active_hunter fails with no active");
    pp::require(!ctrl.dispatchAction("delete_active_hunter").ok,
                "activemgmt: dispatch delete_active_hunter fails with no active");
    pp::require(!ctrl.dispatchAction("delete_active_episode_marker", "12").ok,
                "activemgmt: dispatch delete_active_episode_marker fails with no active");
    pp::require(!ctrl.dispatchAction("clear_active_episode_markers").ok,
                "activemgmt: dispatch clear_active_episode_markers fails with no active");

    // Create active hunter and seed two episode markers.
    pp::require(ctrl.createHunter("Alpha", true).ok, "activemgmt: create Alpha");
    pp::require(store.profileExists("Alpha"), "activemgmt: Alpha exists");
    pp::EpisodeMarker ep12;
    ep12.firstDigit = 1;
    ep12.secondDigit = 2;
    ep12.token = "ABCDE";
    pp::EpisodeMarker ep21;
    ep21.firstDigit = 2;
    ep21.secondDigit = 1;
    ep21.token = "FGHIJ";
    store.saveEpisodeMarker("Alpha", ep12);
    store.saveEpisodeMarker("Alpha", ep21);

    // Copy active hunter via dispatchAction.
    pp::require(ctrl.dispatchAction("copy_active_hunter", "AlphaCopy").ok,
                "activemgmt: dispatch copy_active_hunter succeeds");
    pp::require(store.profileExists("AlphaCopy"), "activemgmt: AlphaCopy created on disk");
    pp::require(ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "Alpha",
                "activemgmt: active profile remains Alpha after copy");

    // Rename active hunter via dispatchAction (updates disk, active name, and last_hunter).
    pp::require(ctrl.dispatchAction("rename_active_hunter", "Bravo").ok,
                "activemgmt: dispatch rename_active_hunter succeeds");
    pp::require(!store.profileExists("Alpha") && store.profileExists("Bravo"),
                "activemgmt: Alpha moved to Bravo on disk");
    pp::require(ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "Bravo",
                "activemgmt: active profile name updated to Bravo");
    pp::require(store.loadConfig().lastHunter() == "Bravo",
                "activemgmt: config last_hunter updated to Bravo");

    // Malformed payload rejected for delete_active_episode_marker.
    pp::require(!ctrl.dispatchAction("delete_active_episode_marker", "1").ok,
                "activemgmt: short payload rejected");
    pp::require(!ctrl.dispatchAction("delete_active_episode_marker", "1a").ok,
                "activemgmt: non-digit payload rejected");

    // Delete single episode marker for active hunter.
    pp::require(ctrl.dispatchAction("delete_active_episode_marker", "12").ok,
                "activemgmt: delete_active_episode_marker 12 succeeds");
    pp::require(!ctrl.deleteActiveHunterEpisodeMarker(1, 2).ok,
                "activemgmt: deleting marker 12 again fails cleanly");

    // Clear remaining episode markers for active hunter.
    pp::require(ctrl.dispatchAction("clear_active_episode_markers").ok,
                "activemgmt: clear_active_episode_markers succeeds");
    pp::require(ctrl.lastStatusMessage().find("Cleared 1 episode marker") != std::string::npos,
                "activemgmt: clear status reports 1 removed marker");

    // Two-step delete confirmation for active hunter.
    pp::require(ctrl.dispatchAction("delete_active_hunter").ok,
                "activemgmt: delete_active_hunter requests confirmation");
    pp::require(ctrl.isConfirmingDeleteHunter() &&
                    ctrl.pendingDeleteHunter() == "Bravo",
                "activemgmt: pending delete target is Bravo");
    pp::require(ctrl.dispatchAction("confirm_delete").ok,
                "activemgmt: confirm_delete removes Bravo");
    pp::require(!store.profileExists("Bravo") && !ctrl.flow().activeProfile().has_value(),
                "activemgmt: Bravo deleted and active profile cleared");
    pp::require(store.loadConfig().lastHunter().empty(),
                "activemgmt: config last_hunter cleared after delete");
}

void testEpisodeMarkerSaveAndViewModel() {
    using namespace pp::profile;
    using namespace pp::ui;

    const auto tmpDir = std::filesystem::temp_directory_path() / "pp_ms_ep_marker_save_vm_test";
    struct Cleanup {
        std::filesystem::path dir;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
        }
    } cleanup{tmpDir};
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir);

    SandboxProfileStore store(SandboxRoot::fromPath(tmpDir));
    CareerCatalog catalog;
    ScreenFlowTrace trace;
    MenuController ctrl(store, catalog);
    ctrl.setFlowTrace(&trace);

    // No active profile guards.
    pp::require(!ctrl.saveActiveHunterEpisodeMarker(1, 1, "ABCDE").ok,
                "epvm: saveActiveHunterEpisodeMarker fails with no active profile");
    pp::require(ctrl.listActiveHunterEpisodeMarkers().empty(),
                "epvm: listActiveHunterEpisodeMarkers empty with no active profile");
    pp::require(!ctrl.loadActiveHunterEpisodeMarker(1, 1).has_value(),
                "epvm: loadActiveHunterEpisodeMarker nullopt with no active profile");
    pp::require(!ctrl.buildActiveProfileEpisodeMarkersViewModel().has_value(),
                "epvm: buildActiveProfileEpisodeMarkersViewModel nullopt with no active profile");

    // Validation errors on saveHunterEpisodeMarker.
    pp::require(!ctrl.saveHunterEpisodeMarker("   ", 1, 1, "ABCDE").ok,
                "epvm: blank hunter name rejected");
    pp::require(!ctrl.saveHunterEpisodeMarker("Ghost", 1, 1, "ABCDE").ok,
                "epvm: missing hunter profile rejected");

    // Create and navigate to ProfileSelect.
    pp::require(ctrl.createHunter("Tracker", true).ok, "epvm: create Tracker");
    pp::require(ctrl.flow().transitionTo(ScreenId::ProfileSelect).ok,
                "epvm: transition to ProfileSelect");

    // Empty markers view model.
    const auto emptyVm = ctrl.buildActiveProfileEpisodeMarkersViewModel();
    pp::require(emptyVm.has_value() && emptyVm->rows.empty() &&
                    emptyVm->screenKey == "active_profile_episode_markers",
                "epvm: empty markers view model has no rows");
    pp::require(emptyVm->summaryLines.size() >= 2u &&
                    emptyVm->summaryLines[1] == "No episode markers saved.",
                "epvm: empty markers summary reported");

    // Malformed dispatch payloads.
    pp::require(!ctrl.dispatchAction("save_episode_marker", "Tracker11=ABCDE").ok,
                "epvm: save_episode_marker missing colon rejected");
    pp::require(!ctrl.dispatchAction("save_episode_marker", "Tracker:1a=ABCDE").ok,
                "epvm: save_episode_marker non-digit rejected");
    pp::require(!ctrl.dispatchAction("save_episode_marker", "Tracker:11=").ok,
                "epvm: save_episode_marker empty token rejected");
    pp::require(!ctrl.dispatchAction("save_active_episode_marker", "1").ok,
                "epvm: save_active_episode_marker short digits rejected");
    pp::require(!ctrl.dispatchAction("save_active_episode_marker", "12=").ok,
                "epvm: save_active_episode_marker empty token rejected");
    pp::require(!ctrl.saveActiveHunterEpisodeMarker(1, 2, "123").ok,
                "epvm: invalid token rejected by serializer");

    // Save via dispatchAction with default token and explicit token.
    pp::require(ctrl.dispatchAction("save_episode_marker", "Tracker:11").ok,
                "epvm: save_episode_marker default token succeeds");
    pp::require(ctrl.dispatchAction("save_active_episode_marker", "23=FGHIJ").ok,
                "epvm: save_active_episode_marker explicit token succeeds");

    const auto listed = ctrl.listActiveHunterEpisodeMarkers();
    pp::require(listed.size() == 2u && listed[0] == "ep11.dat" && listed[1] == "ep23.dat",
                "epvm: listActiveHunterEpisodeMarkers returns sorted ep*.dat files");

    const auto ep11 = ctrl.loadActiveHunterEpisodeMarker(1, 1);
    const auto ep23 = ctrl.loadActiveHunterEpisodeMarker(2, 3);
    pp::require(ep11.has_value() && ep11->token == "ABCDE",
                "epvm: ep11 loaded with default token ABCDE");
    pp::require(ep23.has_value() && ep23->token == "FGHIJ",
                "epvm: ep23 loaded with token FGHIJ");
    pp::require(!ctrl.loadActiveHunterEpisodeMarker(3, 1).has_value(),
                "epvm: missing ep31 returns nullopt");

    // Write a corrupt marker file and verify the view model marks it Corrupt cleanly.
    const auto corruptPath =
        store.root().resolveNested({"profiles", "Tracker", "ep31.dat"});
    store.root().writeTextFileAtomic(corruptPath, "BAD\r\n");

    const auto vm = ctrl.buildActiveProfileEpisodeMarkersViewModel("Saved Episodes");
    pp::require(vm.has_value() && vm->title == "Saved Episodes" && vm->rows.size() == 3u,
                "epvm: populated markers view model has 3 rows");
    pp::require(vm->rows[0].id == "ep11.dat" && vm->rows[0].badge == "OK" &&
                    vm->rows[0].subtitle == "E1M1 token=ABCDE",
                "epvm: ep11 row OK");
    pp::require(vm->rows[1].id == "ep23.dat" && vm->rows[1].badge == "OK" &&
                    vm->rows[1].subtitle == "E2M3 token=FGHIJ",
                "epvm: ep23 row OK");
    pp::require(vm->rows[2].id == "ep31.dat" && vm->rows[2].badge == "Corrupt",
                "epvm: ep31 row marked Corrupt");
    pp::require(vm->summaryLines.size() >= 2u && vm->summaryLines[1] == "Corrupt: 1",
                "epvm: summary reports Corrupt: 1");
}

void testHunterEpisodeMarkerInspectionAndViewModel() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;
    using pp::ui::ScreenId;

    ScopedTempDir tmp("hunter_ep_markers_vm");
    const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
    const SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // Blank / whitespace / nonexistent hunter guards.
    pp::require(ctrl.listHunterEpisodeMarkers("").empty(),
                "hepvm: empty name list returns empty");
    pp::require(ctrl.listHunterEpisodeMarkers("   \t").empty(),
                "hepvm: whitespace name list returns empty");
    pp::require(ctrl.listHunterEpisodeMarkers("Missing").empty(),
                "hepvm: missing hunter list returns empty");
    pp::require(!ctrl.loadHunterEpisodeMarker("", 1, 1).has_value(),
                "hepvm: empty name load returns nullopt");
    pp::require(!ctrl.loadHunterEpisodeMarker("Missing", 1, 1).has_value(),
                "hepvm: missing hunter load returns nullopt");
    pp::require(!ctrl.buildHunterEpisodeMarkersViewModel("").has_value(),
                "hepvm: empty name vm returns nullopt");
    pp::require(!ctrl.buildHunterEpisodeMarkersViewModel("   ").has_value(),
                "hepvm: whitespace name vm returns nullopt");
    pp::require(!ctrl.buildHunterEpisodeMarkersViewModel("Missing").has_value(),
                "hepvm: missing hunter vm returns nullopt");

    // Create a hunter without making it active.
    HunterProfileState st;
    st.name = "Scout";
    st.credits = 450;
    st.unlockedEpisode = {2, 2};
    pp::profile::saveProfileState(store, st, false);
    pp::require(!ctrl.flow().activeProfile().has_value(),
                "hepvm: Scout is not active");

    // Empty marker list view model.
    const auto emptyVm = ctrl.buildHunterEpisodeMarkersViewModel("Scout", "Scout Markers");
    pp::require(emptyVm.has_value() && emptyVm->screenKey == "profile_episode_markers" &&
                    emptyVm->title == "Scout Markers" && emptyVm->rows.empty(),
                "hepvm: empty Scout vm");
    pp::require(emptyVm->creditsBadge == "CREDIT: $450",
                "hepvm: empty Scout vm carries creditsBadge");
    pp::require(emptyVm->summaryLines.size() == 2u &&
                    emptyVm->summaryLines[0] == "Hunter: Scout | Unlocked: E2M2 | Markers: 0" &&
                    emptyVm->summaryLines[1] == "No episode markers saved.",
                "hepvm: empty Scout summary lines");

    // Save two valid markers and plant one corrupt marker.
    pp::require(ctrl.saveHunterEpisodeMarker("Scout", 1, 1).ok,
                "hepvm: save ep11 default token");
    pp::require(ctrl.saveHunterEpisodeMarker("Scout", 2, 2, "XYZAB").ok,
                "hepvm: save ep22 custom token");
    root.writeTextFileAtomic(
        root.resolveNested({"profiles", "Scout", "ep31.dat"}),
        "bad");

    const auto listed = ctrl.listHunterEpisodeMarkers("Scout");
    pp::require(listed.size() == 3u && listed[0] == "ep11.dat" &&
                    listed[1] == "ep22.dat" && listed[2] == "ep31.dat",
                "hepvm: list returns sorted markers including corrupt file");

    const auto m11 = ctrl.loadHunterEpisodeMarker("Scout", 1, 1);
    const auto m22 = ctrl.loadHunterEpisodeMarker("Scout", 2, 2);
    const auto m31 = ctrl.loadHunterEpisodeMarker("Scout", 3, 1);
    pp::require(m11.has_value() && m11->token == "ABCDE",
                "hepvm: load ep11 returns default token");
    pp::require(m22.has_value() && m22->token == "XYZAB",
                "hepvm: load ep22 returns custom token");
    pp::require(!m31.has_value(),
                "hepvm: load corrupt ep31 returns nullopt");

    const auto popVm = ctrl.buildHunterEpisodeMarkersViewModel("Scout");
    pp::require(popVm.has_value() && popVm->screenKey == "profile_episode_markers" &&
                    popVm->rows.size() == 3u,
                "hepvm: populated vm has 3 rows");
    pp::require(popVm->rows[0].id == "ep11.dat" && popVm->rows[0].badge == "OK" &&
                    popVm->rows[0].subtitle == "E1M1 token=ABCDE",
                "hepvm: ep11 row OK");
    pp::require(popVm->rows[1].id == "ep22.dat" && popVm->rows[1].badge == "OK" &&
                    popVm->rows[1].subtitle == "E2M2 token=XYZAB",
                "hepvm: ep22 row OK");
    pp::require(popVm->rows[2].id == "ep31.dat" && popVm->rows[2].badge == "Corrupt",
                "hepvm: ep31 row marked Corrupt");
    pp::require(popVm->summaryLines.size() >= 2u && popVm->summaryLines[1] == "Corrupt: 1",
                "hepvm: populated vm reports Corrupt: 1");

    // Corrupt DinoPrefs.txt should still render the hunter's markers gracefully.
    root.writeTextFileAtomic(
        root.resolveNested({"profiles", "Scout", pp::profile::kDinoPrefsFileName}),
        "set hunter_name \"unterminated\r\n");
    const auto corruptPrefsVm = ctrl.buildHunterEpisodeMarkersViewModel("Scout");
    pp::require(corruptPrefsVm.has_value() && corruptPrefsVm->creditsBadge.empty() &&
                    corruptPrefsVm->rows.size() == 3u &&
                    corruptPrefsVm->summaryLines[0] == "Hunter: Scout | Markers: 3",
                "hepvm: corrupt DinoPrefs omits credits/unlocked but keeps marker rows");
}

void testProfileBackupEpisodeMarkerInspectionAndViewModel() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;

    ScopedTempDir tmp("backup_ep_markers_vm");
    const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
    const SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // Blank / whitespace / nonexistent backup guards.
    pp::require(!store.loadProfileBackupEpisodeMarker("missing_snap", 1, 1).has_value(),
                "bepvm: store missing backup marker returns nullopt");
    bool threwInvalid = false;
    try {
        (void)store.loadProfileBackupEpisodeMarker("../escape", 1, 1);
    } catch (const std::exception&) {
        threwInvalid = true;
    }
    pp::require(threwInvalid, "bepvm: store rejects invalid snapshot component");

    pp::require(ctrl.listHunterBackupEpisodeMarkers("").empty(),
                "bepvm: empty name list returns empty");
    pp::require(ctrl.listHunterBackupEpisodeMarkers("   \t").empty(),
                "bepvm: whitespace name list returns empty");
    pp::require(ctrl.listHunterBackupEpisodeMarkers("Missing").empty(),
                "bepvm: missing backup list returns empty");
    pp::require(!ctrl.loadHunterBackupEpisodeMarker("", 1, 1).has_value(),
                "bepvm: empty name load returns nullopt");
    pp::require(!ctrl.loadHunterBackupEpisodeMarker("Missing", 1, 1).has_value(),
                "bepvm: missing backup load returns nullopt");
    pp::require(!ctrl.buildProfileBackupEpisodeMarkersViewModel("").has_value(),
                "bepvm: empty name vm returns nullopt");
    pp::require(!ctrl.buildProfileBackupEpisodeMarkersViewModel("   ").has_value(),
                "bepvm: whitespace name vm returns nullopt");
    pp::require(!ctrl.buildProfileBackupEpisodeMarkersViewModel("Missing").has_value(),
                "bepvm: missing backup vm returns nullopt");

    // Create a profile and back it up with no episode markers.
    HunterProfileState st;
    st.name = "Tracker";
    st.credits = 600;
    st.unlockedEpisode = {3, 1};
    pp::profile::saveProfileState(store, st, false);
    pp::require(ctrl.backupHunter("Tracker", "snap_empty").ok,
                "bepvm: backup empty profile");

    const auto emptyVm =
        ctrl.buildProfileBackupEpisodeMarkersViewModel("snap_empty", "Empty Snapshot");
    pp::require(emptyVm.has_value() && emptyVm->screenKey == "profile_backup_episode_markers" &&
                    emptyVm->title == "Empty Snapshot" && emptyVm->rows.empty(),
                "bepvm: empty backup vm");
    pp::require(emptyVm->creditsBadge == "CREDIT: $600",
                "bepvm: empty backup vm carries creditsBadge");
    pp::require(emptyVm->summaryLines.size() == 2u &&
                    emptyVm->summaryLines[0] == "Backup: snap_empty | Unlocked: E3M1 | Markers: 0" &&
                    emptyVm->summaryLines[1] == "No episode markers saved.",
                "bepvm: empty backup summary lines");

    // Save two valid markers, back up to snap_full, and plant one corrupt marker in the backup.
    pp::require(ctrl.saveHunterEpisodeMarker("Tracker", 1, 2).ok,
                "bepvm: save ep12 default token");
    pp::require(ctrl.saveHunterEpisodeMarker("Tracker", 3, 1, "QRSUV").ok,
                "bepvm: save ep31 custom token");
    pp::require(ctrl.backupHunter("Tracker", "snap_full").ok,
                "bepvm: backup profile with markers");
    root.writeTextFileAtomic(
        root.resolveNested({pp::profile::kProfileBackupsDirName, "snap_full", "ep41.dat"}),
        "bad");

    const auto listed = ctrl.listHunterBackupEpisodeMarkers("snap_full");
    pp::require(listed.size() == 3u && listed[0] == "ep12.dat" &&
                    listed[1] == "ep31.dat" && listed[2] == "ep41.dat",
                "bepvm: list returns sorted backup markers including corrupt file");

    const auto m12 = ctrl.loadHunterBackupEpisodeMarker("snap_full", 1, 2);
    const auto m31 = ctrl.loadHunterBackupEpisodeMarker("snap_full", 3, 1);
    const auto m41 = ctrl.loadHunterBackupEpisodeMarker("snap_full", 4, 1);
    pp::require(m12.has_value() && m12->token == "ABCDE",
                "bepvm: load backup ep12 returns default token");
    pp::require(m31.has_value() && m31->token == "QRSUV",
                "bepvm: load backup ep31 returns custom token");
    pp::require(!m41.has_value(),
                "bepvm: load corrupt backup ep41 returns nullopt");

    const auto popVm = ctrl.buildProfileBackupEpisodeMarkersViewModel("snap_full");
    pp::require(popVm.has_value() && popVm->screenKey == "profile_backup_episode_markers" &&
                    popVm->title == "Backup Episode Markers" && popVm->rows.size() == 3u,
                "bepvm: populated backup vm has 3 rows");
    pp::require(popVm->rows[0].id == "ep12.dat" && popVm->rows[0].badge == "OK" &&
                    popVm->rows[0].subtitle == "E1M2 token=ABCDE",
                "bepvm: backup ep12 row OK");
    pp::require(popVm->rows[1].id == "ep31.dat" && popVm->rows[1].badge == "OK" &&
                    popVm->rows[1].subtitle == "E3M1 token=QRSUV",
                "bepvm: backup ep31 row OK");
    pp::require(popVm->rows[2].id == "ep41.dat" && popVm->rows[2].badge == "Corrupt",
                "bepvm: backup ep41 row marked Corrupt");
    pp::require(popVm->summaryLines.size() >= 2u && popVm->summaryLines[1] == "Corrupt: 1",
                "bepvm: populated backup vm reports Corrupt: 1");

    // Corrupt DinoPrefs.txt in backup should still render the backup's markers gracefully.
    root.writeTextFileAtomic(
        root.resolveNested({pp::profile::kProfileBackupsDirName, "snap_full",
                            pp::profile::kDinoPrefsFileName}),
        "set hunter_name \"unterminated\r\n");
    const auto corruptPrefsVm = ctrl.buildProfileBackupEpisodeMarkersViewModel("snap_full");
    pp::require(corruptPrefsVm.has_value() && corruptPrefsVm->creditsBadge.empty() &&
                    corruptPrefsVm->rows.size() == 3u &&
                    corruptPrefsVm->summaryLines[0] == "Backup: snap_full | Markers: 3",
                "bepvm: corrupt backup DinoPrefs omits credits/unlocked but keeps marker rows");
}

void testHunterAndBackupTrophyRoomInspection() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;
    using pp::ui::TrophyRecord;
    using pp::ui::TrophySortOrder;

    ScopedTempDir tmp("hunter_backup_trophy_room_vm");
    const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
    const SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // Blank / whitespace / missing guards.
    pp::require(!ctrl.inspectHunterTrophyActor("", "Trophy-0").has_value(),
                "trvm: empty hunter actor returns nullopt");
    pp::require(!ctrl.inspectHunterTrophyActor("   ", "Trophy-0").has_value(),
                "trvm: whitespace hunter actor returns nullopt");
    pp::require(!ctrl.inspectHunterTrophyActor("Ghost", "").has_value(),
                "trvm: empty actor returns nullopt");
    pp::require(!ctrl.inspectHunterTrophyActor("Ghost", "   ").has_value(),
                "trvm: whitespace actor returns nullopt");
    pp::require(!ctrl.inspectHunterTrophyActor("Missing", "Trophy-0").has_value(),
                "trvm: missing hunter actor returns nullopt");
    pp::require(!ctrl.buildHunterTrophyRoomViewModel("").has_value(),
                "trvm: empty hunter vm returns nullopt");
    pp::require(!ctrl.buildHunterTrophyRoomViewModel("   \t").has_value(),
                "trvm: whitespace hunter vm returns nullopt");
    pp::require(!ctrl.buildHunterTrophyRoomViewModel("Missing").has_value(),
                "trvm: missing hunter vm returns nullopt");

    pp::require(!ctrl.inspectProfileBackupTrophyActor("", "Trophy-0").has_value(),
                "trvm: empty backup actor returns nullopt");
    pp::require(!ctrl.inspectProfileBackupTrophyActor("Missing", "Trophy-0").has_value(),
                "trvm: missing backup actor returns nullopt");
    pp::require(!ctrl.inspectProfileBackupTrophyActor("snap1", "   ").has_value(),
                "trvm: whitespace backup actor returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyRoomViewModel("").has_value(),
                "trvm: empty backup vm returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyRoomViewModel("Missing").has_value(),
                "trvm: missing backup vm returns nullopt");

    // Persist a hunter with 3 trophies across 2 species.
    HunterProfileState ranger;
    ranger.name = "Ranger";
    ranger.credits = 2450;
    ranger.trophies.push_back(TrophyRecord{"Raptor", "male", 320, "MapA", "e1m1"});
    ranger.trophies.push_back(TrophyRecord{"Rex", "female", 8500, "MapB", "e2m1"});
    ranger.trophies.push_back(TrophyRecord{"Raptor", "female", 410, "MapA", "e1m2"});
    pp::profile::saveProfileState(store, ranger);

    // Select a different active hunter to prove inspection does not mutate active state.
    HunterProfileState active;
    active.name = "ActiveOne";
    active.credits = 900;
    pp::profile::saveProfileState(store, active);
    pp::require(ctrl.selectHunter("ActiveOne").ok, "trvm: select ActiveOne");

    const auto card = ctrl.inspectHunterTrophyActor("Ranger", "Trophy-Rex-1");
    pp::require(card.has_value() && card->actorName == "Trophy-Rex-1",
                "trvm: inspectHunterTrophyActor finds Trophy-Rex-1");
    pp::require(!ctrl.inspectHunterTrophyActor("Ranger", "Trophy-Missing-99").has_value(),
                "trvm: inspectHunterTrophyActor missing actor returns nullopt");

    const auto rangerVm =
        ctrl.buildHunterTrophyRoomViewModel("Ranger", TrophySortOrder::WeightDescending);
    pp::require(rangerVm.has_value(), "trvm: ranger vm present");
    pp::require(rangerVm->screenKey == "profile_trophy_room" &&
                    rangerVm->title == "Trophy Room" &&
                    rangerVm->creditsBadge == "CREDIT: $2450",
                "trvm: ranger vm metadata");
    pp::require(!rangerVm->summaryLines.empty() &&
                    rangerVm->summaryLines[0] == "Hunter: Ranger",
                "trvm: ranger vm owner summary line");
    pp::require(rangerVm->rows.size() == 3u &&
                    rangerVm->rows[0].title == "Rex" &&
                    rangerVm->rows[0].badge == "Best" &&
                    rangerVm->rows[1].title == "Raptor" &&
                    rangerVm->rows[1].badge == "Best" &&
                    rangerVm->rows[2].title == "Raptor" &&
                    rangerVm->rows[2].badge == "Trophy",
                "trvm: ranger vm sorted by weight desc with personal best badges");

    const auto filteredVm =
        ctrl.buildHunterTrophyRoomViewModel("Ranger", TrophySortOrder::SlotIndex, "raptor");
    pp::require(filteredVm.has_value() && filteredVm->rows.size() == 2u,
                "trvm: ranger vm species filter narrows to 2 raptors");

    // Active profile must remain untouched.
    pp::require(ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "ActiveOne",
                "trvm: active profile unchanged after inspection");

    // Backup snapshot, then modify live Ranger trophies.
    pp::require(store.backupProfile("Ranger", "snap_ranger"), "trvm: backup Ranger");
    ranger.credits = 100;
    ranger.trophies.clear();
    pp::profile::saveProfileState(store, ranger);

    const auto liveEmptyVm = ctrl.buildHunterTrophyRoomViewModel("Ranger");
    pp::require(liveEmptyVm.has_value() && liveEmptyVm->rows.empty() &&
                    liveEmptyVm->creditsBadge == "CREDIT: $100",
                "trvm: live ranger vm reflects cleared trophies");

    const auto backupCard = ctrl.inspectProfileBackupTrophyActor("snap_ranger", "Trophy-Raptor-2");
    pp::require(backupCard.has_value() && backupCard->actorName == "Trophy-Raptor-2",
                "trvm: backup actor inspection preserves Trophy-Raptor-2");

    const auto backupVm = ctrl.buildProfileBackupTrophyRoomViewModel(
        "snap_ranger", TrophySortOrder::WeightDescending, "Raptor");
    pp::require(backupVm.has_value(), "trvm: backup vm present");
    pp::require(backupVm->screenKey == "profile_backup_trophy_room" &&
                    backupVm->title == "Backup Trophy Room" &&
                    backupVm->creditsBadge == "CREDIT: $2450",
                "trvm: backup vm metadata");
    pp::require(!backupVm->summaryLines.empty() &&
                    backupVm->summaryLines[0] == "Snapshot: snap_ranger",
                "trvm: backup vm owner summary line");
    pp::require(backupVm->rows.size() == 2u &&
                    backupVm->rows[0].title == "Raptor" &&
                    backupVm->rows[0].badge == "Best",
                "trvm: backup vm filtered rows");

    // Corrupt DinoPrefs.txt in backup -> returns nullopt cleanly.
    root.writeTextFileAtomic(
        root.resolveNested({pp::profile::kProfileBackupsDirName, "snap_ranger",
                            pp::profile::kDinoPrefsFileName}),
        "set hunter_name \"unterminated\r\n");
    pp::require(!ctrl.inspectProfileBackupTrophyActor("snap_ranger", "Trophy-0").has_value(),
                "trvm: corrupt backup actor returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyRoomViewModel("snap_ranger").has_value(),
                "trvm: corrupt backup vm returns nullopt");
}

void testTrophyRoomInfoTextExport() {
    using namespace pp::ui;

    ScopedTempDir tmp("menus_saves_trophy_info_export");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    pp::profile::SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // No active profile -> nullopt.
    pp::require(!ctrl.exportActiveTrophyRoomInfoText().has_value(),
                "trexp: inactive export returns nullopt");

    // Blank / whitespace / missing guards.
    pp::require(!ctrl.exportHunterTrophyRoomInfoText("").has_value(),
                "trexp: empty hunter name returns nullopt");
    pp::require(!ctrl.exportHunterTrophyRoomInfoText("   ").has_value(),
                "trexp: whitespace hunter name returns nullopt");
    pp::require(!ctrl.exportHunterTrophyRoomInfoText("Missing").has_value(),
                "trexp: missing hunter returns nullopt");
    pp::require(!ctrl.exportProfileBackupTrophyRoomInfoText("").has_value(),
                "trexp: empty snapshot name returns nullopt");
    pp::require(!ctrl.exportProfileBackupTrophyRoomInfoText("   ").has_value(),
                "trexp: whitespace snapshot name returns nullopt");
    pp::require(!ctrl.exportProfileBackupTrophyRoomInfoText("MissingSnap").has_value(),
                "trexp: missing snapshot returns nullopt");

    // Create active empty profile -> returns empty string (not nullopt).
    pp::require(ctrl.createHunter("ActiveEmpty").ok, "trexp: create ActiveEmpty");
    const auto emptyActiveText = ctrl.exportActiveTrophyRoomInfoText();
    pp::require(emptyActiveText.has_value() && emptyActiveText->empty(),
                "trexp: active empty trophy room exports empty string");

    // Persist a separate hunter profile with trophies.
    HunterProfileState ranger;
    ranger.name = "Ranger";
    ranger.credits = 1800;
    TrophyRecord t0;
    t0.species = "Raptor";
    t0.weight = 310;
    t0.sex = "female";
    t0.missionName = "M1";
    t0.mapName = "ZoneA";
    TrophyRecord t1;
    t1.species = "Rex";
    t1.weight = 9200;
    t1.sex = "male";
    t1.missionName = "M2";
    t1.mapName = "ZoneB";
    TrophyRecord t2;
    t2.species = "Raptor";
    t2.weight = 480;
    t2.sex = "male";
    t2.missionName = "M3";
    t2.mapName = "ZoneC";
    ranger.trophies = {t0, t1, t2};
    pp::profile::saveProfileState(store, ranger);

    // Export named hunter sorted by weight desc without mutating active profile.
    const auto rangerText =
        ctrl.exportHunterTrophyRoomInfoText("Ranger", TrophySortOrder::WeightDescending);
    pp::require(rangerText.has_value(), "trexp: ranger export present");
    const auto posRex = rangerText->find("Rex (Personal Best)");
    const auto posRaptorBest = rangerText->find("Raptor (Personal Best)");
    const auto posRaptorLow = rangerText->find("310 lbs");
    pp::require(posRex != std::string::npos && posRaptorBest != std::string::npos &&
                    posRaptorLow != std::string::npos &&
                    posRex < posRaptorBest && posRaptorBest < posRaptorLow,
                "trexp: ranger export sorted by weight desc with personal best titles");
    pp::require(rangerText->find("Actor: Trophy-Rex-1") != std::string::npos &&
                    rangerText->find("Zone: ZoneB") != std::string::npos,
                "trexp: ranger export includes actor and zone lines");

    // Species filter narrows export to Raptors only.
    const auto rangerRaptorText = ctrl.exportHunterTrophyRoomInfoText(
        "Ranger", TrophySortOrder::WeightDescending, "raptor");
    pp::require(rangerRaptorText.has_value() &&
                    rangerRaptorText->find("Rex") == std::string::npos &&
                    rangerRaptorText->find("480 lbs") != std::string::npos &&
                    rangerRaptorText->find("310 lbs") != std::string::npos,
                "trexp: ranger export respects case-insensitive species filter");

    // Active profile remains untouched.
    pp::require(ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "ActiveEmpty",
                "trexp: active profile unchanged after named export");

    // Select Ranger and verify exportActiveTrophyRoomInfoText matches.
    pp::require(ctrl.selectHunter("Ranger").ok, "trexp: select Ranger");
    const auto activeRangerText =
        ctrl.exportActiveTrophyRoomInfoText(TrophySortOrder::WeightDescending, "raptor");
    pp::require(activeRangerText.has_value() && *activeRangerText == *rangerRaptorText,
                "trexp: active export matches named hunter export");

    // Backup snapshot, then clear live Ranger trophies.
    pp::require(store.backupProfile("Ranger", "snap_export"), "trexp: backup Ranger");
    ranger.trophies.clear();
    pp::profile::saveProfileState(store, ranger);

    const auto clearedLiveText = ctrl.exportHunterTrophyRoomInfoText("Ranger");
    pp::require(clearedLiveText.has_value() && clearedLiveText->empty(),
                "trexp: cleared live ranger exports empty string");

    const auto backupText = ctrl.exportProfileBackupTrophyRoomInfoText(
        "snap_export", TrophySortOrder::WeightDescending, "Rex");
    pp::require(backupText.has_value() &&
                    backupText->find("Rex (Personal Best)") != std::string::npos &&
                    backupText->find("9200 lbs") != std::string::npos &&
                    backupText->find("Raptor") == std::string::npos,
                "trexp: backup export preserves Rex trophy and filters out Raptors");

    // Corrupt DinoPrefs.txt in backup -> nullopt.
    root.writeTextFileAtomic(
        root.resolveNested({pp::profile::kProfileBackupsDirName, "snap_export",
                            pp::profile::kDinoPrefsFileName}),
        "set hunter_name \"unterminated\r\n");
    pp::require(!ctrl.exportProfileBackupTrophyRoomInfoText("snap_export").has_value(),
                "trexp: corrupt backup export returns nullopt");
}

void testTrophyRoomActiveAndPersonalBestsViewModels() {
    using namespace pp::ui;

    ScopedTempDir tmp("menus_saves_trophy_active_pb");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    pp::profile::SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // No active profile -> nullopt for both active helpers.
    pp::require(!ctrl.buildActiveTrophyRoomViewModel().has_value(),
                "trpb: inactive active TrophyRoom VM returns nullopt");
    pp::require(!ctrl.buildActiveTrophyPersonalBestsViewModel().has_value(),
                "trpb: inactive active PersonalBests VM returns nullopt");

    // Blank / whitespace / missing guards.
    pp::require(!ctrl.buildHunterTrophyPersonalBestsViewModel("").has_value(),
                "trpb: empty hunter PB returns nullopt");
    pp::require(!ctrl.buildHunterTrophyPersonalBestsViewModel("   ").has_value(),
                "trpb: whitespace hunter PB returns nullopt");
    pp::require(!ctrl.buildHunterTrophyPersonalBestsViewModel("Missing").has_value(),
                "trpb: missing hunter PB returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyPersonalBestsViewModel("").has_value(),
                "trpb: empty snapshot PB returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyPersonalBestsViewModel("   ").has_value(),
                "trpb: whitespace snapshot PB returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyPersonalBestsViewModel("MissingSnap").has_value(),
                "trpb: missing snapshot PB returns nullopt");

    // Empty active profile returns valid VM with empty rows and "No trophies recorded."
    pp::require(ctrl.createHunter("EmptyActive").ok, "trpb: create EmptyActive");
    const auto emptyPb = ctrl.buildActiveTrophyPersonalBestsViewModel();
    pp::require(emptyPb.has_value() && emptyPb->rows.empty() &&
                    emptyPb->screenKey == "active_trophy_personal_bests" &&
                    emptyPb->summaryLines.size() >= 4 &&
                    emptyPb->summaryLines.back() == "No trophies recorded.",
                "trpb: empty active PB VM reports no trophies");

    // Persist a separate hunter profile with duplicate species weights to verify PB selection.
    HunterProfileState scout;
    scout.name = "Scout";
    scout.credits = 2400;
    TrophyRecord s0;
    s0.species = "Raptor";
    s0.weight = 320;
    s0.sex = "female";
    s0.missionName = "M1";
    s0.mapName = "ZoneA";
    TrophyRecord s1;
    s1.species = "Raptor";
    s1.weight = 510;
    s1.sex = "male";
    s1.missionName = "M2";
    s1.mapName = "ZoneB";
    TrophyRecord s2;
    s2.species = "Rex";
    s2.weight = 8900;
    s2.sex = "male";
    s2.missionName = "M3";
    s2.mapName = "ZoneC";
    scout.trophies = {s0, s1, s2};
    pp::profile::saveProfileState(store, scout);

    const auto hunterPb = ctrl.buildHunterTrophyPersonalBestsViewModel("Scout");
    pp::require(hunterPb.has_value() &&
                    hunterPb->screenKey == "profile_trophy_personal_bests" &&
                    hunterPb->title == "Personal Bests" &&
                    hunterPb->creditsBadge == "CREDIT: $2400" &&
                    hunterPb->rows.size() == 2u,
                "trpb: hunter PB VM has 2 personal best rows");
    pp::require(hunterPb->summaryLines[0] == "Hunter: Scout" &&
                    hunterPb->summaryLines[1] == "Personal bests: 2" &&
                    hunterPb->summaryLines[2] == "Total trophies: 3",
                "trpb: hunter PB VM summary lines match");
    pp::require(hunterPb->rows[0].title == "Raptor" &&
                    hunterPb->rows[0].value == "510 lbs" &&
                    hunterPb->rows[0].badge == "PB" &&
                    hunterPb->rows[0].id == "Trophy-Raptor-1" &&
                    hunterPb->rows[0].previewAssetKey == "ssm:trophy_sign_raptor" &&
                    hunterPb->rows[0].subtitle == "510 lbs | male | M2",
                "trpb: hunter PB row 0 picks heaviest Raptor");
    pp::require(hunterPb->rows[1].title == "Rex" &&
                    hunterPb->rows[1].value == "8900 lbs" &&
                    hunterPb->rows[1].badge == "PB" &&
                    hunterPb->rows[1].id == "Trophy-Rex-2",
                "trpb: hunter PB row 1 picks Rex");

    // Active profile remains untouched.
    pp::require(ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "EmptyActive",
                "trpb: active profile unchanged after named PB VM");

    // Select Scout and verify active Trophy Room VM + active PB VM.
    pp::require(ctrl.selectHunter("Scout").ok, "trpb: select Scout");
    const auto activeVm =
        ctrl.buildActiveTrophyRoomViewModel(TrophySortOrder::WeightDescending, "raptor");
    pp::require(activeVm.has_value() &&
                    activeVm->screenKey == "active_trophy_room" &&
                    activeVm->title == "Trophy Room" &&
                    activeVm->creditsBadge == "CREDIT: $2400" &&
                    activeVm->summaryLines[0] == "Hunter: Scout" &&
                    activeVm->rows.size() == 2u,
                "trpb: active TrophyRoom VM filters and sorts properly");

    const auto activePb = ctrl.buildActiveTrophyPersonalBestsViewModel();
    pp::require(activePb.has_value() && activePb->rows.size() == 2u &&
                    activePb->rows[0].value == "510 lbs" &&
                    activePb->rows[1].value == "8900 lbs",
                "trpb: active PB VM matches Scout trophies");

    // Backup snapshot, clear live Scout trophies, verify backup isolation.
    pp::require(store.backupProfile("Scout", "snap_pb"), "trpb: backup Scout");
    scout.trophies.clear();
    pp::profile::saveProfileState(store, scout);

    const auto clearedPb = ctrl.buildHunterTrophyPersonalBestsViewModel("Scout");
    pp::require(clearedPb.has_value() && clearedPb->rows.empty(),
                "trpb: cleared live hunter PB VM is empty");

    const auto backupPb =
        ctrl.buildProfileBackupTrophyPersonalBestsViewModel("snap_pb", "Saved Bests");
    pp::require(backupPb.has_value() &&
                    backupPb->screenKey == "profile_backup_trophy_personal_bests" &&
                    backupPb->title == "Saved Bests" &&
                    backupPb->summaryLines[0] == "Snapshot: snap_pb" &&
                    backupPb->rows.size() == 2u &&
                    backupPb->rows[0].value == "510 lbs" &&
                    backupPb->rows[1].value == "8900 lbs",
                "trpb: backup PB VM preserves snapshot personal bests");

    // Corrupt DinoPrefs.txt in backup -> nullopt.
    root.writeTextFileAtomic(
        root.resolveNested({pp::profile::kProfileBackupsDirName, "snap_pb",
                            pp::profile::kDinoPrefsFileName}),
        "set hunter_name \"unterminated\r\n");
    pp::require(!ctrl.buildProfileBackupTrophyPersonalBestsViewModel("snap_pb").has_value(),
                "trpb: corrupt backup PB VM returns nullopt");
}

void testTrophyRoomHeaviestAndSpeciesSummary() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;
    using pp::ui::TrophyRecord;

    ScopedTempDir tmp("tr_species_summary");
    const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // No active profile -> nullopt.
    pp::require(!ctrl.heaviestActiveTrophyForSpecies("Raptor").has_value(),
                "trss: inactive heaviest returns nullopt");
    pp::require(!ctrl.buildActiveTrophySpeciesSummaryViewModel().has_value(),
                "trss: inactive species summary returns nullopt");

    // Blank/whitespace/missing guards.
    pp::require(!ctrl.heaviestHunterTrophyForSpecies("", "Raptor").has_value(),
                "trss: empty hunter heaviest returns nullopt");
    pp::require(!ctrl.heaviestHunterTrophyForSpecies("Ghost", "   ").has_value(),
                "trss: whitespace species heaviest returns nullopt");
    pp::require(!ctrl.heaviestHunterTrophyForSpecies("Ghost", "Raptor").has_value(),
                "trss: missing hunter heaviest returns nullopt");
    pp::require(!ctrl.heaviestProfileBackupTrophyForSpecies("", "Raptor").has_value(),
                "trss: empty backup heaviest returns nullopt");
    pp::require(!ctrl.heaviestProfileBackupTrophyForSpecies("   ", "Raptor").has_value(),
                "trss: whitespace backup heaviest returns nullopt");
    pp::require(!ctrl.heaviestProfileBackupTrophyForSpecies("MissingSnap", "Raptor").has_value(),
                "trss: missing backup heaviest returns nullopt");
    pp::require(!ctrl.buildHunterTrophySpeciesSummaryViewModel("").has_value(),
                "trss: empty hunter summary returns nullopt");
    pp::require(!ctrl.buildHunterTrophySpeciesSummaryViewModel("   ").has_value(),
                "trss: whitespace hunter summary returns nullopt");
    pp::require(!ctrl.buildHunterTrophySpeciesSummaryViewModel("Ghost").has_value(),
                "trss: missing hunter summary returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophySpeciesSummaryViewModel("MissingSnap").has_value(),
                "trss: missing backup summary returns nullopt");

    // Empty active profile summary.
    pp::require(ctrl.createHunter("EmptyH").ok, "trss: create EmptyH");
    const auto emptySummary = ctrl.buildActiveTrophySpeciesSummaryViewModel();
    pp::require(emptySummary.has_value() &&
                    emptySummary->screenKey == "active_trophy_species_summary" &&
                    emptySummary->rows.empty() &&
                    emptySummary->summaryLines.size() == 4u &&
                    emptySummary->summaryLines[1] == "Species: 0" &&
                    emptySummary->summaryLines[2] == "Total trophies: 0" &&
                    emptySummary->summaryLines[3] == "No trophies recorded.",
                "trss: empty active summary has expected empty text");

    // Persist a second hunter with mixed-case duplicate species.
    HunterProfileState ranger;
    ranger.name = "Ranger";
    ranger.credits = 3100;
    ranger.trophies = {
        TrophyRecord{"Rex", "male", 8500, "ZoneC", "M3"},
        TrophyRecord{"raptor", "female", 400, "ZoneA", "M1"},
        TrophyRecord{"Raptor", "male", 520, "", ""},
        TrophyRecord{"Trike", "female", 6200, "ZoneD", "M4"},
        TrophyRecord{"REX", "male", 9100, "ZoneE", "M5"},
    };
    pp::profile::saveProfileState(store, ranger);

    // Inspect named hunter without mutating active EmptyH.
    const auto hunterHeaviest = ctrl.heaviestHunterTrophyForSpecies("Ranger", "rAPtOr");
    pp::require(hunterHeaviest.has_value() &&
                    hunterHeaviest->species == "Raptor" &&
                    hunterHeaviest->weightLabel == "520 lbs" &&
                    hunterHeaviest->actorName == "Trophy-Raptor-2",
                "trss: heaviest hunter lookup is case-insensitive and picks heaviest");
    pp::require(!ctrl.heaviestHunterTrophyForSpecies("Ranger", "Stego").has_value(),
                "trss: missing species returns nullopt");

    const auto hunterSummary = ctrl.buildHunterTrophySpeciesSummaryViewModel("Ranger");
    pp::require(hunterSummary.has_value() &&
                    hunterSummary->screenKey == "profile_trophy_species_summary" &&
                    hunterSummary->creditsBadge == "CREDIT: $3100" &&
                    hunterSummary->rows.size() == 3u,
                "trss: hunter summary groups into 3 species");
    pp::require(hunterSummary->summaryLines[0] == "Hunter: Ranger" &&
                    hunterSummary->summaryLines[1] == "Species: 3" &&
                    hunterSummary->summaryLines[2] == "Total trophies: 5",
                "trss: hunter summary header counts match");
    // Alphabetical by lowercase key: raptor, rex, trike.
    pp::require(hunterSummary->rows[0].id == "raptor" &&
                    hunterSummary->rows[0].badge == "2x" &&
                    hunterSummary->rows[0].value == "520 lbs" &&
                    hunterSummary->rows[0].previewAssetKey == "ssm:trophy_sign_raptor" &&
                    hunterSummary->rows[0].subtitle == "Count: 2 | Best: 520 lbs | male",
                "trss: raptor row groups mixed case and omits blank mission");
    pp::require(hunterSummary->rows[1].id == "rex" &&
                    hunterSummary->rows[1].badge == "2x" &&
                    hunterSummary->rows[1].value == "9100 lbs" &&
                    hunterSummary->rows[1].subtitle == "Count: 2 | Best: 9100 lbs | male | M5",
                "trss: rex row picks heaviest and includes mission");
    pp::require(hunterSummary->rows[2].id == "trike" &&
                    hunterSummary->rows[2].badge == "1x" &&
                    hunterSummary->rows[2].value == "6200 lbs",
                "trss: trike row has 1x badge");

    // Active profile unchanged.
    pp::require(ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "EmptyH",
                "trss: active profile untouched after named hunter queries");

    // Select Ranger and verify active helpers.
    pp::require(ctrl.selectHunter("Ranger").ok, "trss: select Ranger");
    const auto activeHeaviest = ctrl.heaviestActiveTrophyForSpecies("rex");
    pp::require(activeHeaviest.has_value() &&
                    activeHeaviest->weightLabel == "9100 lbs" &&
                    activeHeaviest->actorName == "Trophy-REX-4",
                "trss: active heaviest lookup matches Rex");
    const auto activeSummary = ctrl.buildActiveTrophySpeciesSummaryViewModel("My Species");
    pp::require(activeSummary.has_value() &&
                    activeSummary->title == "My Species" &&
                    activeSummary->rows.size() == 3u,
                "trss: active species summary uses custom title and 3 rows");

    // Backup isolation after clearing live Ranger trophies.
    pp::require(store.backupProfile("Ranger", "snap_ss"), "trss: backup Ranger");
    ranger.trophies.clear();
    pp::profile::saveProfileState(store, ranger);

    pp::require(!ctrl.heaviestHunterTrophyForSpecies("Ranger", "rex").has_value(),
                "trss: cleared live hunter heaviest returns nullopt");
    const auto backupHeaviest = ctrl.heaviestProfileBackupTrophyForSpecies("snap_ss", "REX");
    pp::require(backupHeaviest.has_value() && backupHeaviest->weightLabel == "9100 lbs",
                "trss: backup heaviest preserved after live clear");
    const auto backupSummary =
        ctrl.buildProfileBackupTrophySpeciesSummaryViewModel("snap_ss", "Snap Species");
    pp::require(backupSummary.has_value() &&
                    backupSummary->screenKey == "profile_backup_trophy_species_summary" &&
                    backupSummary->title == "Snap Species" &&
                    backupSummary->summaryLines[0] == "Snapshot: snap_ss" &&
                    backupSummary->rows.size() == 3u,
                "trss: backup species summary preserved after live clear");

    // Corrupt DinoPrefs.txt in backup -> nullopt.
    root.writeTextFileAtomic(
        root.resolveNested({pp::profile::kProfileBackupsDirName, "snap_ss",
                            pp::profile::kDinoPrefsFileName}),
        "set hunter_name \"unterminated\r\n");
    pp::require(!ctrl.heaviestProfileBackupTrophyForSpecies("snap_ss", "rex").has_value(),
                "trss: corrupt backup heaviest returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophySpeciesSummaryViewModel("snap_ss").has_value(),
                "trss: corrupt backup summary returns nullopt");
}

void testTrophyRoomLightestAndRecent() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;
    using pp::ui::TrophyRecord;
    using pp::ui::TrophyRoomGallery;

    ScopedTempDir tmp("tr_light_recent");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // 1. Direct TrophyRoomGallery::lightestForSpecies checks.
    const std::vector<TrophyRecord> direct = {
        TrophyRecord{"Rex", "male", 8500, "ZoneC", "M3"},
        TrophyRecord{"raptor", "female", 400, "ZoneA", "M1"},
        TrophyRecord{"RAPTOR", "male", 520, "ZoneB", "M2"},
        TrophyRecord{"Raptor", "male", 390, "ZoneD", ""},
    };
    const auto gallery = TrophyRoomGallery::build(direct);
    pp::require(gallery.lightestForSpecies("") == nullptr &&
                    gallery.lightestForSpecies("   ") == nullptr &&
                    gallery.lightestForSpecies("Trike") == nullptr,
                "trlr: blank/missing species returns nullptr");
    const auto* lightRaptor = gallery.lightestForSpecies("rApToR");
    pp::require(lightRaptor != nullptr &&
                    lightRaptor->trophy.weight == 390 &&
                    lightRaptor->slotIndex == 3u,
                "trlr: lightestForSpecies is case-insensitive and picks minimum weight");

    // 2. Inactive profile guards.
    pp::require(!ctrl.lightestActiveTrophyForSpecies("Rex").has_value(),
                "trlr: inactive lightest returns nullopt");
    pp::require(!ctrl.buildActiveTrophyRecentViewModel().has_value(),
                "trlr: inactive recent view model returns nullopt");
    pp::require(!ctrl.lightestHunterTrophyForSpecies("   ", "Rex").has_value() &&
                    !ctrl.lightestHunterTrophyForSpecies("Missing", "Rex").has_value() &&
                    !ctrl.lightestProfileBackupTrophyForSpecies("   ", "Rex").has_value() &&
                    !ctrl.lightestProfileBackupTrophyForSpecies("Missing", "Rex").has_value(),
                "trlr: blank/missing hunter or backup lightest returns nullopt");
    pp::require(!ctrl.buildHunterTrophyRecentViewModel("   ").has_value() &&
                    !ctrl.buildHunterTrophyRecentViewModel("Missing").has_value() &&
                    !ctrl.buildProfileBackupTrophyRecentViewModel("   ").has_value() &&
                    !ctrl.buildProfileBackupTrophyRecentViewModel("Missing").has_value(),
                "trlr: blank/missing hunter or backup recent view model returns nullopt");

    // 3. Empty active hunter.
    pp::require(ctrl.createHunter("EmptyLR", true).ok, "trlr: create EmptyLR");
    const auto emptyRecent = ctrl.buildActiveTrophyRecentViewModel();
    pp::require(emptyRecent.has_value() &&
                    emptyRecent->screenKey == "active_trophy_recent" &&
                    emptyRecent->rows.empty() &&
                    emptyRecent->summaryLines.size() == 4u &&
                    emptyRecent->summaryLines[1] == "Showing: 0 of 0" &&
                    emptyRecent->summaryLines[2] == "Total trophies: 0" &&
                    emptyRecent->summaryLines[3] == "No trophies recorded.",
                "trlr: empty active recent view model has expected empty text");

    // 4. Persist Ranger with 4 trophies (including one blank mission).
    HunterProfileState ranger;
    ranger.name = "Ranger";
    ranger.credits = 4200;
    ranger.trophies = direct;
    pp::profile::saveProfileState(store, ranger);

    // Query Ranger without mutating active EmptyLR.
    const auto hunterLight = ctrl.lightestHunterTrophyForSpecies("Ranger", "raptor");
    pp::require(hunterLight.has_value() &&
                    hunterLight->weightLabel == "390 lbs" &&
                    hunterLight->actorName == "Trophy-Raptor-3",
                "trlr: lightest hunter lookup matches Raptor slot 3");
    pp::require(!ctrl.lightestHunterTrophyForSpecies("Ranger", "   ").has_value() &&
                    !ctrl.lightestHunterTrophyForSpecies("Ranger", "Stego").has_value(),
                "trlr: blank/missing species on hunter returns nullopt");

    const auto hunterRecent = ctrl.buildHunterTrophyRecentViewModel("Ranger", 2, "Last Two");
    pp::require(hunterRecent.has_value() &&
                    hunterRecent->screenKey == "profile_trophy_recent" &&
                    hunterRecent->title == "Last Two" &&
                    hunterRecent->creditsBadge == "CREDIT: $4200" &&
                    hunterRecent->summaryLines[0] == "Hunter: Ranger" &&
                    hunterRecent->summaryLines[1] == "Showing: 2 of 4" &&
                    hunterRecent->summaryLines[2] == "Total trophies: 4" &&
                    hunterRecent->rows.size() == 2u,
                "trlr: hunter recent view model caps at maxCount=2");
    pp::require(hunterRecent->rows[0].id == "Trophy-Raptor-3" &&
                    hunterRecent->rows[0].badge == "#4" &&
                    hunterRecent->rows[0].value == "390 lbs" &&
                    hunterRecent->rows[0].subtitle == "390 lbs | male | ZoneD",
                "trlr: first recent row is slot 3");
    pp::require(hunterRecent->rows[1].id == "Trophy-RAPTOR-2" &&
                    hunterRecent->rows[1].badge == "#3" &&
                    hunterRecent->rows[1].value == "520 lbs" &&
                    hunterRecent->rows[1].subtitle == "520 lbs | male | M2",
                "trlr: second recent row is slot 2");

    // Active profile untouched.
    pp::require(ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "EmptyLR",
                "trlr: active profile unchanged after named hunter queries");

    // 5. Select Ranger and check active helpers (including maxCount=0).
    pp::require(ctrl.selectHunter("Ranger").ok, "trlr: select Ranger");
    const auto activeLight = ctrl.lightestActiveTrophyForSpecies("REX");
    pp::require(activeLight.has_value() &&
                    activeLight->weightLabel == "8500 lbs" &&
                    activeLight->actorName == "Trophy-Rex-0",
                "trlr: active lightest lookup matches Rex");
    const auto activeZero = ctrl.buildActiveTrophyRecentViewModel(0);
    pp::require(activeZero.has_value() &&
                    activeZero->rows.empty() &&
                    activeZero->summaryLines[1] == "Showing: 0 of 4",
                "trlr: maxCount=0 shows 0 of 4");

    // 6. Backup isolation after clearing live Ranger trophies.
    pp::require(store.backupProfile("Ranger", "snap_lr"), "trlr: backup Ranger");
    ranger.trophies.clear();
    pp::profile::saveProfileState(store, ranger);

    pp::require(!ctrl.lightestHunterTrophyForSpecies("Ranger", "raptor").has_value(),
                "trlr: cleared live hunter lightest returns nullopt");
    const auto backupLight = ctrl.lightestProfileBackupTrophyForSpecies("snap_lr", "RAPTOR");
    pp::require(backupLight.has_value() && backupLight->weightLabel == "390 lbs",
                "trlr: backup lightest preserved after live clear");
    const auto backupRecent =
        ctrl.buildProfileBackupTrophyRecentViewModel("snap_lr", 3, "Snap Recent");
    pp::require(backupRecent.has_value() &&
                    backupRecent->screenKey == "profile_backup_trophy_recent" &&
                    backupRecent->title == "Snap Recent" &&
                    backupRecent->summaryLines[0] == "Snapshot: snap_lr" &&
                    backupRecent->summaryLines[1] == "Showing: 3 of 4" &&
                    backupRecent->rows.size() == 3u &&
                    backupRecent->rows[0].id == "Trophy-Raptor-3" &&
                    backupRecent->rows[2].id == "Trophy-raptor-1",
                "trlr: backup recent view model preserved in reverse order");

    // Corrupt DinoPrefs.txt in backup -> nullopt.
    root.writeTextFileAtomic(
        root.resolveNested({pp::profile::kProfileBackupsDirName, "snap_lr",
                            pp::profile::kDinoPrefsFileName}),
        "set hunter_name \"unterminated\r\n");
    pp::require(!ctrl.lightestProfileBackupTrophyForSpecies("snap_lr", "raptor").has_value(),
                "trlr: corrupt backup lightest returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyRecentViewModel("snap_lr").has_value(),
                "trlr: corrupt backup recent view model returns nullopt");
}

void testTrophyRoomExtremesAndFilteredView() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("trophy_extremes_filtered");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog cat;
    MenuController ctrl(store, cat);

    // 1) Empty gallery extremes and filteredSigns.
    const auto emptyGallery = TrophyRoomGallery::build({});
    pp::require(emptyGallery.heaviest() == nullptr, "tref: empty heaviest is nullptr");
    pp::require(emptyGallery.lightest() == nullptr, "tref: empty lightest is nullptr");
    pp::require(emptyGallery.filteredSigns(TrophySortOrder::WeightDescending).empty(),
                "tref: empty filteredSigns is empty");

    // 2) Inactive controller guards.
    pp::require(!ctrl.heaviestActiveTrophy().has_value(), "tref: inactive heaviest returns nullopt");
    pp::require(!ctrl.lightestActiveTrophy().has_value(), "tref: inactive lightest returns nullopt");
    pp::require(!ctrl.buildActiveTrophyFilteredViewModel().has_value(),
                "tref: inactive filtered vm returns nullopt");

    // 3) Blank / missing hunter and backup guards.
    pp::require(!ctrl.heaviestHunterTrophy("   ").has_value(), "tref: blank hunter heaviest nullopt");
    pp::require(!ctrl.lightestHunterTrophy("missing").has_value(),
                "tref: missing hunter lightest nullopt");
    pp::require(!ctrl.heaviestProfileBackupTrophy("").has_value(),
                "tref: blank backup heaviest nullopt");
    pp::require(!ctrl.lightestProfileBackupTrophy("missing_snap").has_value(),
                "tref: missing backup lightest nullopt");
    pp::require(!ctrl.buildHunterTrophyFilteredViewModel("missing").has_value(),
                "tref: missing hunter filtered vm nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyFilteredViewModel("missing_snap").has_value(),
                "tref: missing backup filtered vm nullopt");

    // 4) Gallery overall extremes and filteredSigns sorting.
    const std::vector<TrophyRecord> trophies = {
        {"Raptor", "male", 320, "Map1", "Mission11"},
        {"Trex", "female", 12000, "Map2", "Mission12"},
        {"Raptor", "female", 480, "Map1", "Mission13"},
        {"Stego", "male", 6100, "Map3", "Mission14"},
    };
    const auto gallery = TrophyRoomGallery::build(trophies);
    pp::require(gallery.heaviest() != nullptr && gallery.heaviest()->trophy.species == "Trex" &&
                    gallery.heaviest()->trophy.weight == 12000,
                "tref: gallery heaviest picks Trex 12000");
    pp::require(gallery.lightest() != nullptr && gallery.lightest()->trophy.species == "Raptor" &&
                    gallery.lightest()->trophy.weight == 320,
                "tref: gallery lightest picks Raptor 320");
    const auto filteredRaptors =
        gallery.filteredSigns(TrophySortOrder::WeightDescending, "raptor", "  ", 300);
    pp::require(filteredRaptors.size() == 2u &&
                    filteredRaptors[0]->trophy.weight == 480 &&
                    filteredRaptors[1]->trophy.weight == 320,
                "tref: filteredSigns matches case-insensitive species and sorts by weight desc");
    const auto filteredFemales =
        gallery.filteredSigns(TrophySortOrder::SpeciesAscending, "", "FEMALE", 400);
    pp::require(filteredFemales.size() == 2u &&
                    filteredFemales[0]->trophy.species == "Raptor" &&
                    filteredFemales[1]->trophy.species == "Trex",
                "tref: filteredSigns matches sex + minWeight and sorts by species asc");

    // 5) Active profile empty trophy room.
    pp::require(ctrl.createHunter("ExtHunter").ok, "tref: create ExtHunter");
    pp::require(!ctrl.heaviestActiveTrophy().has_value(), "tref: empty active heaviest nullopt");
    pp::require(!ctrl.lightestActiveTrophy().has_value(), "tref: empty active lightest nullopt");
    const auto emptyVm = ctrl.buildActiveTrophyFilteredViewModel("raptor", "male", 100);
    pp::require(emptyVm.has_value() && emptyVm->rows.empty() &&
                    emptyVm->screenKey == "active_trophy_filtered",
                "tref: empty active filtered vm has zero rows");
    pp::require(!emptyVm->summaryLines.empty() &&
                    emptyVm->summaryLines.back() == "No trophies recorded.",
                "tref: empty active filtered vm reports no trophies recorded");

    // 6) Seed trophies, persist, backup, and verify active/hunter/backup helpers.
    ctrl.flow().activeProfile()->trophies = trophies;
    pp::require(ctrl.saveActiveHunter().ok, "tref: save ExtHunter trophies");
    pp::require(ctrl.backupActiveHunter("snap_ef").ok, "tref: backup snap_ef");

    const auto heavyAct = ctrl.heaviestActiveTrophy();
    const auto lightAct = ctrl.lightestActiveTrophy();
    pp::require(heavyAct.has_value() && heavyAct->species == "Trex" &&
                    heavyAct->weightLabel == "12000 lbs",
                "tref: active heaviest is Trex 12000 lbs");
    pp::require(lightAct.has_value() && lightAct->species == "Raptor" &&
                    lightAct->weightLabel == "320 lbs",
                "tref: active lightest is Raptor 320 lbs");

    const auto vmAct = ctrl.buildActiveTrophyFilteredViewModel(
        {}, "male", 500, TrophySortOrder::WeightDescending);
    pp::require(vmAct.has_value() && vmAct->rows.size() == 1u &&
                    vmAct->rows[0].title == "Stego" && vmAct->rows[0].value == "6100 lbs",
                "tref: active filtered vm matches male >= 500");

    const auto vmNoMatch = ctrl.buildActiveTrophyFilteredViewModel("trike", {}, 0);
    pp::require(vmNoMatch.has_value() && vmNoMatch->rows.empty() &&
                    !vmNoMatch->summaryLines.empty() &&
                    vmNoMatch->summaryLines.back() == "No matching trophies.",
                "tref: active filtered vm reports no matching trophies");

    // Named hunter query without mutating active profile.
    ctrl.flow().activeProfile()->trophies.clear();
    const auto heavyHunt = ctrl.heaviestHunterTrophy("ExtHunter");
    const auto lightHunt = ctrl.lightestHunterTrophy("ExtHunter");
    pp::require(heavyHunt.has_value() && heavyHunt->species == "Trex" &&
                    lightHunt.has_value() && lightHunt->species == "Raptor" &&
                    ctrl.flow().activeProfile()->trophies.empty(),
                "tref: named hunter extremes do not mutate active profile");
    const auto vmHunt = ctrl.buildHunterTrophyFilteredViewModel(
        "ExtHunter", "raptor", "female", 400, TrophySortOrder::SlotIndex);
    pp::require(vmHunt.has_value() && vmHunt->rows.size() == 1u &&
                    vmHunt->rows[0].value == "480 lbs" &&
                    vmHunt->screenKey == "profile_trophy_filtered",
                "tref: hunter filtered vm matches raptor female >= 400");

    // Backup isolation after clearing live hunter on disk.
    pp::require(ctrl.saveActiveHunter().ok, "tref: save cleared ExtHunter");
    pp::require(!ctrl.heaviestHunterTrophy("ExtHunter").has_value(),
                "tref: cleared live hunter has no heaviest");
    const auto heavyBak = ctrl.heaviestProfileBackupTrophy("snap_ef");
    const auto lightBak = ctrl.lightestProfileBackupTrophy("snap_ef");
    pp::require(heavyBak.has_value() && heavyBak->species == "Trex" &&
                    lightBak.has_value() && lightBak->species == "Raptor",
                "tref: backup retains extremes after live clear");
    const auto vmBak = ctrl.buildProfileBackupTrophyFilteredViewModel(
        "snap_ef", {}, "female", 0, TrophySortOrder::WeightDescending);
    pp::require(vmBak.has_value() && vmBak->rows.size() == 2u &&
                    vmBak->rows[0].title == "Trex" && vmBak->rows[1].title == "Raptor" &&
                    vmBak->screenKey == "profile_backup_trophy_filtered",
                "tref: backup filtered vm matches female trophies sorted desc");

    // Corrupt backup DinoPrefs.txt.
    root.writeTextFileAtomic(
        root.resolveNested({pp::profile::kProfileBackupsDirName, "snap_ef",
                            pp::profile::kDinoPrefsFileName}),
        "set hunter_name \"unterminated\r\n");
    pp::require(!ctrl.heaviestProfileBackupTrophy("snap_ef").has_value(),
                "tref: corrupt backup heaviest returns nullopt");
    pp::require(!ctrl.lightestProfileBackupTrophy("snap_ef").has_value(),
                "tref: corrupt backup lightest returns nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyFilteredViewModel("snap_ef").has_value(),
                "tref: corrupt backup filtered vm returns nullopt");
}

void testTrophyRoomWeightsLocationAndFilteredExport() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("trophy_weights_loc_export");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog cat;
    MenuController ctrl(store, cat);

    // 1) Empty gallery weight stats, location queries, and filtered export.
    const auto emptyGallery = TrophyRoomGallery::build({});
    pp::require(emptyGallery.totalWeight() == 0, "trwle: empty totalWeight is 0");
    pp::require(emptyGallery.averageWeight() == 0.0, "trwle: empty averageWeight is 0.0");
    pp::require(emptyGallery.signsForZone("Map1").empty(), "trwle: empty signsForZone");
    pp::require(emptyGallery.signsForMission("Mission11").empty(), "trwle: empty signsForMission");
    pp::require(emptyGallery.exportFilteredInfoText().empty(),
                "trwle: empty exportFilteredInfoText");

    // 2) Inactive controller guards.
    pp::require(!ctrl.exportActiveTrophyFilteredInfoText().has_value(),
                "trwle: inactive filtered export nullopt");
    pp::require(!ctrl.buildActiveTrophyZoneViewModel("Map1").has_value(),
                "trwle: inactive zone vm nullopt");
    pp::require(!ctrl.buildActiveTrophyMissionViewModel("Mission11").has_value(),
                "trwle: inactive mission vm nullopt");

    // 3) Blank / missing hunter and backup guards.
    pp::require(!ctrl.exportHunterTrophyFilteredInfoText("  ").has_value(),
                "trwle: blank hunter filtered export nullopt");
    pp::require(!ctrl.exportHunterTrophyFilteredInfoText("missing").has_value(),
                "trwle: missing hunter filtered export nullopt");
    pp::require(!ctrl.exportProfileBackupTrophyFilteredInfoText("").has_value(),
                "trwle: blank backup filtered export nullopt");
    pp::require(!ctrl.exportProfileBackupTrophyFilteredInfoText("missing_snap").has_value(),
                "trwle: missing backup filtered export nullopt");
    pp::require(!ctrl.buildHunterTrophyZoneViewModel("missing", "Map1").has_value(),
                "trwle: missing hunter zone vm nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyMissionViewModel("missing_snap", "Mission11")
                     .has_value(),
                "trwle: missing backup mission vm nullopt");

    // 4) Large-weight 64-bit sum check (no int32 overflow).
    const auto bigGallery = TrophyRoomGallery::build({
        {"Trex", "male", 1500000000, "MapA", "M1"},
        {"Trex", "female", 1500000000, "MapA", "M2"},
    });
    pp::require(bigGallery.totalWeight() == 3000000000LL,
                "trwle: totalWeight avoids int32 overflow");
    pp::require(bigGallery.averageWeight() == 1500000000.0,
                "trwle: averageWeight exact for 64-bit sum");

    // 5) Populated gallery location filtering and filtered export.
    const std::vector<TrophyRecord> trophies = {
        {"Raptor", "male", 320, "Map1", "Mission11"},
        {"Trex", "female", 12000, "Map2", ""},
        {"Raptor", "female", 480, "map1", "Mission11"},
        {"Stego", "male", 6100, "Map1", "Mission14"},
    };
    const auto gallery = TrophyRoomGallery::build(trophies);
    pp::require(gallery.totalWeight() == 18900, "trwle: gallery totalWeight == 18900");
    pp::require(gallery.averageWeight() == 4725.0, "trwle: gallery averageWeight == 4725.0");
    pp::require(gallery.signsForZone("   ").empty(), "trwle: blank zone query returns empty");
    pp::require(gallery.signsForMission("").empty(), "trwle: blank mission query returns empty");

    const auto map1Desc = gallery.signsForZone("MAP1", TrophySortOrder::WeightDescending);
    pp::require(map1Desc.size() == 3u && map1Desc[0]->trophy.species == "Stego" &&
                    map1Desc[1]->trophy.weight == 480 && map1Desc[2]->trophy.weight == 320,
                "trwle: signsForZone case-insensitive + sorted weight desc");
    const auto m11Asc = gallery.signsForMission("mission11", TrophySortOrder::SpeciesAscending);
    pp::require(m11Asc.size() == 2u && m11Asc[0]->trophy.weight == 480 &&
                    m11Asc[1]->trophy.weight == 320,
                "trwle: signsForMission case-insensitive + sorted species asc");
    const auto map2Fallback = gallery.signsForMission("map2");
    pp::require(map2Fallback.size() == 1u && map2Fallback[0]->trophy.species == "Trex",
                "trwle: signsForMission uses mapName fallback when missionName is blank");

    const std::string expFiltered = gallery.exportFilteredInfoText(
        TrophySortOrder::WeightDescending, "raptor", "FEMALE", 400);
    pp::require(expFiltered.find("Raptor") != std::string::npos &&
                    expFiltered.find("480 lbs") != std::string::npos &&
                    expFiltered.find("320 lbs") == std::string::npos &&
                    expFiltered.find("Trex") == std::string::npos,
                "trwle: exportFilteredInfoText filters species/sex/minWeight");
    pp::require(gallery.exportInfoText(TrophySortOrder::WeightDescending, "raptor") ==
                    gallery.exportFilteredInfoText(TrophySortOrder::WeightDescending, "raptor"),
                "trwle: exportInfoText delegates to exportFilteredInfoText");

    // 6) Active profile empty trophy room.
    pp::require(ctrl.createHunter("LocHunter").ok, "trwle: create LocHunter");
    const auto emptyZoneVm = ctrl.buildActiveTrophyZoneViewModel("Map1");
    pp::require(emptyZoneVm.has_value() && emptyZoneVm->rows.empty() &&
                    !emptyZoneVm->summaryLines.empty() &&
                    emptyZoneVm->summaryLines.back() == "No trophies recorded.",
                "trwle: empty active zone vm reports no trophies recorded");
    const auto emptyMissionVm = ctrl.buildActiveTrophyMissionViewModel("Mission11");
    pp::require(emptyMissionVm.has_value() && emptyMissionVm->rows.empty() &&
                    !emptyMissionVm->summaryLines.empty() &&
                    emptyMissionVm->summaryLines.back() == "No trophies recorded.",
                "trwle: empty active mission vm reports no trophies recorded");

    // 7) Persist, backup, and verify active/hunter/backup helpers.
    ctrl.flow().activeProfile()->trophies = trophies;
    pp::require(ctrl.saveActiveHunter().ok, "trwle: save LocHunter trophies");
    pp::require(ctrl.backupActiveHunter("snap_loc").ok, "trwle: backup snap_loc");

    const auto actExp = ctrl.exportActiveTrophyFilteredInfoText(
        {}, "male", 500, TrophySortOrder::WeightDescending);
    pp::require(actExp.has_value() && actExp->find("Stego") != std::string::npos &&
                    actExp->find("Raptor") == std::string::npos,
                "trwle: active filtered export matches male >= 500");
    const auto actZone = ctrl.buildActiveTrophyZoneViewModel("Map1");
    pp::require(actZone.has_value() && actZone->screenKey == "active_trophy_zone" &&
                    actZone->rows.size() == 3u && actZone->rows[0].title == "Stego",
                "trwle: active zone vm returns 3 Map1 trophies sorted desc");
    const auto actNoMatch = ctrl.buildActiveTrophyZoneViewModel("Map99");
    pp::require(actNoMatch.has_value() && actNoMatch->rows.empty() &&
                    !actNoMatch->summaryLines.empty() &&
                    actNoMatch->summaryLines.back() == "No matching trophies.",
                "trwle: active zone vm reports no matching trophies");
    const auto actMission = ctrl.buildActiveTrophyMissionViewModel("mission11");
    pp::require(actMission.has_value() && actMission->screenKey == "active_trophy_mission" &&
                    actMission->rows.size() == 2u && actMission->rows[0].value == "480 lbs",
                "trwle: active mission vm returns 2 Mission11 trophies");

    // Named hunter isolation without mutating active profile.
    ctrl.flow().activeProfile()->trophies.clear();
    const auto huntExp = ctrl.exportHunterTrophyFilteredInfoText(
        "LocHunter", "raptor", "female", 400, TrophySortOrder::SlotIndex);
    pp::require(huntExp.has_value() && huntExp->find("480 lbs") != std::string::npos &&
                    ctrl.flow().activeProfile()->trophies.empty(),
                "trwle: hunter filtered export does not mutate active profile");
    const auto huntZone = ctrl.buildHunterTrophyZoneViewModel(
        "LocHunter", "Map1", TrophySortOrder::SpeciesAscending);
    pp::require(huntZone.has_value() && huntZone->screenKey == "profile_trophy_zone" &&
                    huntZone->rows.size() == 3u && huntZone->rows[0].title == "Raptor",
                "trwle: hunter zone vm sorts species asc");
    const auto huntMission = ctrl.buildHunterTrophyMissionViewModel("LocHunter", "Mission14");
    pp::require(huntMission.has_value() && huntMission->screenKey == "profile_trophy_mission" &&
                    huntMission->rows.size() == 1u && huntMission->rows[0].title == "Stego",
                "trwle: hunter mission vm finds Mission14 Stego");

    // Backup isolation after clearing live hunter on disk.
    pp::require(ctrl.saveActiveHunter().ok, "trwle: save cleared LocHunter");
    pp::require(ctrl.buildHunterTrophyZoneViewModel("LocHunter", "Map1")->rows.empty(),
                "trwle: cleared live hunter zone vm is empty");
    const auto bakExp = ctrl.exportProfileBackupTrophyFilteredInfoText(
        "snap_loc", {}, "female", 0, TrophySortOrder::WeightDescending);
    pp::require(bakExp.has_value() && bakExp->find("Trex") != std::string::npos &&
                    bakExp->find("Raptor") != std::string::npos &&
                    bakExp->find("Stego") == std::string::npos,
                "trwle: backup filtered export retains female trophies");
    const auto bakZone = ctrl.buildProfileBackupTrophyZoneViewModel("snap_loc", "Map2");
    pp::require(bakZone.has_value() && bakZone->screenKey == "profile_backup_trophy_zone" &&
                    bakZone->rows.size() == 1u && bakZone->rows[0].title == "Trex",
                "trwle: backup zone vm retains Map2 Trex");
    const auto bakMission = ctrl.buildProfileBackupTrophyMissionViewModel("snap_loc", "Mission11");
    pp::require(bakMission.has_value() &&
                    bakMission->screenKey == "profile_backup_trophy_mission" &&
                    bakMission->rows.size() == 2u,
                "trwle: backup mission vm retains Mission11 trophies");

    // Corrupt backup DinoPrefs.txt.
    root.writeTextFileAtomic(
        root.resolveNested({pp::profile::kProfileBackupsDirName, "snap_loc",
                            pp::profile::kDinoPrefsFileName}),
        "set hunter_name \"unterminated\r\n");
    pp::require(!ctrl.exportProfileBackupTrophyFilteredInfoText("snap_loc").has_value(),
                "trwle: corrupt backup filtered export nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyZoneViewModel("snap_loc", "Map1").has_value(),
                "trwle: corrupt backup zone vm nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyMissionViewModel("snap_loc", "Mission11").has_value(),
                "trwle: corrupt backup mission vm nullopt");
}

void testTrophyRoomWeightStatsAndSummary() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::MenuController;
    using pp::ui::TrophyRecord;
    using pp::ui::TrophyRoomGallery;
    using pp::ui::formatAverageWeightLabel;

    // Empty gallery stats return zeros.
    const auto emptyGallery = TrophyRoomGallery::build({});
    const auto emptyStats = emptyGallery.weightStats();
    pp::require(emptyStats.empty() && emptyStats.count == 0u && emptyStats.totalWeight == 0 &&
                    emptyStats.averageWeight == 0.0 && emptyStats.minWeight == 0 &&
                    emptyStats.maxWeight == 0,
                "trws: empty gallery weightStats zeroed");
    pp::require(formatAverageWeightLabel(0.0) == "0.0 lbs",
                "trws: formatAverageWeightLabel zero");
    pp::require(emptyGallery.weightStatsForSpecies("Trex").empty() &&
                    emptyGallery.weightStatsForZone("Map1").empty() &&
                    emptyGallery.weightStatsForMission("M1").empty() &&
                    emptyGallery.weightStatsForSex("female").empty(),
                "trws: empty gallery sliced weightStats empty");

    // 64-bit overflow safety for weightStats().
    TrophyRecord hugeA{"Trex", "male", 2000000000, "Map1", "M1"};
    TrophyRecord hugeB{"Trex", "female", 2000000000, "Map1", "M1"};
    const auto hugeStats = TrophyRoomGallery::build({hugeA, hugeB}).weightStats();
    pp::require(hugeStats.count == 2u &&
                    hugeStats.totalWeight == 4000000000LL &&
                    hugeStats.minWeight == 2000000000 &&
                    hugeStats.maxWeight == 2000000000 &&
                    hugeStats.averageWeight == 2000000000.0,
                "trws: weightStats avoids int32 overflow");

    // Sliced stats: species, zone, mission (with fallback to mapName), sex (unknown fallback).
    const auto gallery = TrophyRoomGallery::build({
        {"Trex", "female", 8000, "MapA", "Mission1"},
        {"trex", "male", 6000, "MapB", ""},
        {"Raptor", "   ", 400, "MapA", "Mission1"},
    });
    const auto allStats = gallery.weightStats();
    pp::require(allStats.count == 3u && allStats.totalWeight == 14400 &&
                    allStats.minWeight == 400 && allStats.maxWeight == 8000 &&
                    formatAverageWeightLabel(allStats.averageWeight) == "4800.0 lbs",
                "trws: overall weightStats exact");
    const auto trexStats = gallery.weightStatsForSpecies("TREX");
    pp::require(trexStats.count == 2u && trexStats.totalWeight == 14000 &&
                    trexStats.minWeight == 6000 && trexStats.maxWeight == 8000 &&
                    formatAverageWeightLabel(trexStats.averageWeight) == "7000.0 lbs",
                "trws: species weightStats case-insensitive");
    const auto zoneStats = gallery.weightStatsForZone("mapa");
    pp::require(zoneStats.count == 2u && zoneStats.totalWeight == 8400 &&
                    zoneStats.minWeight == 400 && zoneStats.maxWeight == 8000,
                "trws: zone weightStats case-insensitive");
    const auto missionFallbackStats = gallery.weightStatsForMission("mapb");
    pp::require(missionFallbackStats.count == 1u && missionFallbackStats.totalWeight == 6000,
                "trws: mission weightStats falls back to mapName");
    const auto unknownSexStats = gallery.weightStatsForSex("UNKNOWN");
    pp::require(unknownSexStats.count == 1u && unknownSexStats.totalWeight == 400,
                "trws: sex weightStats groups blank sex as unknown");
    pp::require(gallery.weightStatsForSpecies("   ").empty() &&
                    gallery.weightStatsForZone("").empty() &&
                    gallery.weightStatsForMission(" \t ").empty() &&
                    gallery.weightStatsForSex("NoSuch").empty(),
                "trws: blank and missing queries return empty stats");

    // MenuController active / hunter / backup helpers.
    ScopedTempDir tmp("trophy_weight_stats_summary");
    SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    pp::ui::CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    pp::require(!ctrl.activeTrophyWeightStats().has_value(),
                "trws: inactive activeTrophyWeightStats nullopt");
    pp::require(!ctrl.buildActiveTrophyWeightSummaryViewModel().has_value(),
                "trws: inactive active weight summary nullopt");
    pp::require(!ctrl.hunterTrophyWeightStats("Missing").has_value(),
                "trws: missing hunter weightStats nullopt");
    pp::require(!ctrl.buildHunterTrophyWeightSummaryViewModel("   ").has_value(),
                "trws: blank hunter weight summary nullopt");
    pp::require(!ctrl.profileBackupTrophyWeightStats("MissingSnap").has_value(),
                "trws: missing backup weightStats nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyWeightSummaryViewModel("   ").has_value(),
                "trws: blank backup weight summary nullopt");

    pp::require(ctrl.createHunter("WeightEmpty").ok, "trws: create WeightEmpty");
    const auto emptyActStats = ctrl.activeTrophyWeightStats();
    pp::require(emptyActStats.has_value() && emptyActStats->empty(),
                "trws: active empty hunter stats empty");
    const auto emptyActVm = ctrl.buildActiveTrophyWeightSummaryViewModel();
    pp::require(emptyActVm.has_value() &&
                    emptyActVm->screenKey == "active_trophy_weight_summary" &&
                    emptyActVm->rows.empty() &&
                    !emptyActVm->summaryLines.empty() &&
                    emptyActVm->summaryLines.back() == "No trophies recorded.",
                "trws: active empty weight summary view");

    pp::require(ctrl.createHunter("WeightHunter").ok, "trws: create WeightHunter");
    auto& active = *ctrl.flow().activeProfile();
    active.trophies.push_back({"Trex", "female", 8200, "Map1", "M1"});
    active.trophies.push_back({"trex", "male", 7800, "Map2", "M2"});
    active.trophies.push_back({"Raptor", "male", 500, "Map1", "M1"});
    pp::require(ctrl.saveActiveHunter().ok, "trws: save WeightHunter");
    pp::require(ctrl.backupActiveHunter("snap_wt").ok,
                "trws: backup WeightHunter");

    const auto actStats = ctrl.activeTrophyWeightStats();
    pp::require(actStats.has_value() && actStats->count == 3u &&
                    actStats->totalWeight == 16500 &&
                    actStats->minWeight == 500 && actStats->maxWeight == 8200,
                "trws: active weight stats match");
    const auto actVm = ctrl.buildActiveTrophyWeightSummaryViewModel("My Weights");
    pp::require(actVm.has_value() && actVm->title == "My Weights" &&
                    actVm->rows.size() == 5u &&
                    actVm->rows[0].id == "weight_total" &&
                    actVm->rows[0].value == "16500 lbs" &&
                    actVm->rows[1].id == "weight_average" &&
                    actVm->rows[1].value == "5500.0 lbs" &&
                    actVm->rows[2].id == "weight_range" &&
                    actVm->rows[2].value == "500 - 8200 lbs" &&
                    actVm->rows[3].id == "species_weight_raptor" &&
                    actVm->rows[3].value == "1" &&
                    actVm->rows[4].id == "species_weight_trex" &&
                    actVm->rows[4].value == "2",
                "trws: active weight summary view rows exact");

    // Hunter and backup queries work without mutating active profile.
    pp::require(ctrl.selectHunter("WeightEmpty").ok, "trws: switch to WeightEmpty");
    const auto hStats = ctrl.hunterTrophyWeightStats("WeightHunter");
    pp::require(hStats.has_value() && hStats->totalWeight == 16500,
                "trws: hunter weight stats match");
    const auto hVm = ctrl.buildHunterTrophyWeightSummaryViewModel("WeightHunter");
    pp::require(hVm.has_value() && hVm->screenKey == "profile_trophy_weight_summary" &&
                    hVm->rows.size() == 5u,
                "trws: hunter weight summary view");
    const auto bStats = ctrl.profileBackupTrophyWeightStats("snap_wt");
    pp::require(bStats.has_value() && bStats->totalWeight == 16500,
                "trws: backup weight stats match");
    const auto bVm = ctrl.buildProfileBackupTrophyWeightSummaryViewModel("snap_wt");
    pp::require(bVm.has_value() && bVm->screenKey == "profile_backup_trophy_weight_summary" &&
                    bVm->rows.size() == 5u,
                "trws: backup weight summary view");
    pp::require(ctrl.flow().activeProfile()->name == "WeightEmpty",
                "trws: active profile untouched");

    // Corrupt backup DinoPrefs.txt returns nullopt.
    root.writeTextFileAtomic(
        root.resolveNested({pp::profile::kProfileBackupsDirName, "snap_wt",
                            pp::profile::kDinoPrefsFileName}),
        "set hunter_name \"unterminated\r\n");
    pp::require(!ctrl.profileBackupTrophyWeightStats("snap_wt").has_value(),
                "trws: corrupt backup weight stats nullopt");
    pp::require(!ctrl.buildProfileBackupTrophyWeightSummaryViewModel("snap_wt").has_value(),
                "trws: corrupt backup weight summary nullopt");
}

void testTrophyRoomBucketSummariesAndUniqueLists() {
    using pp::ui::TrophyRecord;
    using pp::ui::TrophyRoomGallery;

    // Empty gallery returns empty summaries and unique label lists.
    const auto emptyGallery = TrophyRoomGallery::build({});
    pp::require(emptyGallery.speciesSummaries().empty(), "empty speciesSummaries");
    pp::require(emptyGallery.zoneSummaries().empty(), "empty zoneSummaries");
    pp::require(emptyGallery.missionSummaries().empty(), "empty missionSummaries");
    pp::require(emptyGallery.sexSummaries().empty(), "empty sexSummaries");
    pp::require(emptyGallery.uniqueSpecies().empty(), "empty uniqueSpecies");
    pp::require(emptyGallery.uniqueZones().empty(), "empty uniqueZones");
    pp::require(emptyGallery.uniqueMissions().empty(), "empty uniqueMissions");
    pp::require(emptyGallery.uniqueSexes().empty(), "empty uniqueSexes");

    // Case-insensitive grouping, first-seen label preservation, blanks -> Unknown/unknown,
    // missionName -> mapName fallback, and 64-bit weight totals.
    std::vector<TrophyRecord> trophies;
    TrophyRecord r0;
    r0.species = "TRex";
    r0.sex = "Male";
    r0.weight = 10000;
    r0.mapName = "RedValley";
    r0.missionName = "BigHunt";
    trophies.push_back(r0);

    TrophyRecord r1;
    r1.species = "trex";
    r1.sex = "   "; // grouped under "unknown"
    r1.weight = 12000;
    r1.mapName = "redvalley";
    r1.missionName = "   "; // falls back to mapName "redvalley"
    trophies.push_back(r1);

    TrophyRecord r2;
    r2.species = "   "; // grouped under "Unknown"
    r2.sex = "Female";
    r2.weight = 500;
    r2.mapName = "   "; // grouped under "Unknown"
    r2.missionName = ""; // falls back to empty mapName -> "Unknown"
    trophies.push_back(r2);

    TrophyRecord r3;
    r3.species = "Troodon";
    r3.sex = "male";
    r3.weight = 200;
    r3.mapName = "GreenBasin";
    r3.missionName = "bighunt";
    trophies.push_back(r3);

    const auto gallery = TrophyRoomGallery::build(trophies);

    const auto sp = gallery.speciesSummaries();
    pp::require(sp.size() == 3u, "speciesSummaries size");
    // Sorted by ASCII lower key: "trex", "troodon", "unknown"
    pp::require(sp[0].key == "trex" && sp[0].label == "TRex" &&
                    sp[0].signAssetKey == "ssm:trophy_sign_trex" &&
                    sp[0].stats.count == 2u && sp[0].stats.totalWeight == 22000 &&
                    sp[0].stats.minWeight == 10000 && sp[0].stats.maxWeight == 12000 &&
                    sp[0].heaviest && sp[0].heaviest->slotIndex == 1u &&
                    sp[0].lightest && sp[0].lightest->slotIndex == 0u,
                "trex species bucket");
    pp::require(sp[1].key == "troodon" && sp[1].label == "Troodon" &&
                    sp[1].stats.count == 1u && sp[1].heaviest == sp[1].lightest &&
                    sp[1].heaviest->slotIndex == 3u,
                "troodon species bucket");
    pp::require(sp[2].key == "unknown" && sp[2].label == "Unknown" &&
                    sp[2].stats.count == 1u && sp[2].stats.totalWeight == 500,
                "unknown species bucket");

    const auto zones = gallery.zoneSummaries();
    pp::require(zones.size() == 3u &&
                    zones[0].key == "greenbasin" && zones[0].label == "GreenBasin" &&
                    zones[0].signAssetKey == "ssm:trophy_sign_troodon" &&
                    zones[1].key == "redvalley" && zones[1].label == "RedValley" &&
                    zones[1].signAssetKey == "ssm:trophy_sign_trex" &&
                    zones[1].stats.count == 2u && zones[1].stats.totalWeight == 22000 &&
                    zones[2].key == "unknown" && zones[2].label == "Unknown" &&
                    zones[2].signAssetKey == "ssm:trophy_sign_unknown",
                "zoneSummaries buckets");

    const auto missions = gallery.missionSummaries();
    pp::require(missions.size() == 3u &&
                    missions[0].key == "bighunt" && missions[0].label == "BigHunt" &&
                    missions[0].signAssetKey == "ssm:trophy_sign_trex" &&
                    missions[0].stats.count == 2u && missions[0].stats.totalWeight == 10200 &&
                    missions[1].key == "redvalley" && missions[1].label == "redvalley" &&
                    missions[1].signAssetKey == "ssm:trophy_sign_trex" &&
                    missions[1].stats.count == 1u &&
                    missions[2].key == "unknown" && missions[2].label == "Unknown" &&
                    missions[2].signAssetKey == "ssm:trophy_sign_unknown",
                "missionSummaries buckets");

    const auto sexes = gallery.sexSummaries();
    pp::require(sexes.size() == 3u &&
                    sexes[0].key == "female" && sexes[0].label == "Female" &&
                    sexes[0].signAssetKey == "ssm:trophy_sign_unknown" &&
                    sexes[1].key == "male" && sexes[1].label == "Male" &&
                    sexes[1].signAssetKey == "ssm:trophy_sign_trex" &&
                    sexes[1].stats.count == 2u && sexes[1].stats.totalWeight == 10200 &&
                    sexes[2].key == "unknown" && sexes[2].label == "unknown" &&
                    sexes[2].signAssetKey == "ssm:trophy_sign_trex" &&
                    sexes[2].stats.count == 1u,
                "sexSummaries buckets");

    // findBucketByKey: whitespace/miss rejected, case-insensitive key/label match.
    pp::require(TrophyRoomGallery::findBucketByKey(zones, "") == nullptr &&
                    TrophyRoomGallery::findBucketByKey(zones, "   ") == nullptr &&
                    TrophyRoomGallery::findBucketByKey(zones, "Missing") == nullptr,
                "findBucketByKey guards");
    const auto* redZone =
        TrophyRoomGallery::findBucketByKey(zones, "REDVALLEY");
    pp::require(redZone != nullptr && redZone->label == "RedValley" &&
                    redZone->stats.count == 2u,
                "findBucketByKey case-insensitive match");

    // exportBucketSummaryText: empty vs populated output.
    const std::string emptyExport =
        TrophyRoomGallery::exportBucketSummaryText({}, "Zones");
    pp::require(emptyExport == "Zones\nNone\n", "exportBucketSummaryText empty");
    const std::string zoneExport =
        TrophyRoomGallery::exportBucketSummaryText(zones, "Zones");
    pp::require(zoneExport.find("Zones\n") == 0u &&
                    zoneExport.find("RedValley | Count: 2 | Total: 22000 lbs | "
                                    "Avg: 11000.0 lbs | Range: 10000-12000 lbs | "
                                    "Best: trex 12000 lbs\n") != std::string::npos &&
                    zoneExport.find("Unknown | Count: 1 | Total: 500 lbs | "
                                    "Avg: 500.0 lbs | Range: 500-500 lbs | "
                                    "Best: Unknown 500 lbs\n") != std::string::npos,
                "exportBucketSummaryText populated");

    const auto uSp = gallery.uniqueSpecies();
    pp::require(uSp.size() == 3u && uSp[0] == "TRex" && uSp[1] == "Troodon" &&
                    uSp[2] == "Unknown",
                "uniqueSpecies");
    const auto uZones = gallery.uniqueZones();
    pp::require(uZones.size() == 3u && uZones[0] == "GreenBasin" &&
                    uZones[1] == "RedValley" && uZones[2] == "Unknown",
                "uniqueZones");
    const auto uMissions = gallery.uniqueMissions();
    pp::require(uMissions.size() == 3u && uMissions[0] == "BigHunt" &&
                    uMissions[1] == "redvalley" && uMissions[2] == "Unknown",
                "uniqueMissions");
    const auto uSexes = gallery.uniqueSexes();
    pp::require(uSexes.size() == 3u && uSexes[0] == "Female" && uSexes[1] == "Male" &&
                    uSexes[2] == "unknown",
                "uniqueSexes");

    // 64-bit overflow guard inside bucket summary stats.
    std::vector<TrophyRecord> bigTrophies;
    TrophyRecord b0;
    b0.species = "Mega";
    b0.weight = 1500000000;
    bigTrophies.push_back(b0);
    TrophyRecord b1;
    b1.species = "mega";
    b1.weight = 1500000000;
    bigTrophies.push_back(b1);
    const auto bigSp = TrophyRoomGallery::build(bigTrophies).speciesSummaries();
    pp::require(bigSp.size() == 1u &&
                    bigSp[0].stats.totalWeight == 3000000000LL &&
                    bigSp[0].stats.averageWeight == 1500000000.0,
                "bucket summary 64-bit totalWeight");
}

void testMenuControllerTrophyBucketSummaryExports() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::CareerFlow;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;
    using pp::ui::TrophyRecord;

    ScopedTempDir tmp("menus_saves_bucket_exports");
    const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // Inactive profile -> nullopt for all export helpers.
    pp::require(!ctrl.exportActiveTrophySpeciesSummaryText().has_value(),
                "tbse: inactive active species export nullopt");
    pp::require(!ctrl.exportActiveTrophyZoneSummaryText().has_value(),
                "tbse: inactive active zone export nullopt");
    pp::require(!ctrl.exportActiveTrophyMissionSummaryText().has_value(),
                "tbse: inactive active mission export nullopt");
    pp::require(!ctrl.exportActiveTrophySexSummaryText().has_value(),
                "tbse: inactive active sex export nullopt");

    // Empty / whitespace / missing hunter -> nullopt.
    pp::require(!ctrl.exportHunterTrophySpeciesSummaryText("").has_value() &&
                    !ctrl.exportHunterTrophyZoneSummaryText("   ").has_value() &&
                    !ctrl.exportHunterTrophyMissionSummaryText("NoSuch").has_value() &&
                    !ctrl.exportHunterTrophySexSummaryText("NoSuch").has_value(),
                "tbse: missing/blank hunter exports nullopt");

    // Create EmptyBE as active profile.
    pp::require(ctrl.createHunter("EmptyBE").ok, "tbse: create EmptyBE");
    pp::require(ctrl.exportActiveTrophySpeciesSummaryText() ==
                    std::optional<std::string>("Trophy Species Summary\nNone\n"),
                "tbse: empty active species export");

    // Persist ScoutBE with 2 trophies without making it active.
    HunterProfileState scout;
    scout.name = "ScoutBE";
    scout.credits = 500;
    {
        TrophyRecord t;
        t.species = "TRex";
        t.sex = "Male";
        t.weight = 10000;
        t.missionName = "BigHunt";
        t.mapName = "RedValley";
        scout.trophies.push_back(t);
    }
    {
        TrophyRecord t;
        t.species = "trex";
        t.sex = "Female";
        t.weight = 12000;
        t.missionName = "BigHunt";
        t.mapName = "GreenBasin";
        scout.trophies.push_back(t);
    }
    pp::profile::saveProfileState(store, scout);

    const auto spHunter = ctrl.exportHunterTrophySpeciesSummaryText("ScoutBE", "Species");
    pp::require(spHunter.has_value() &&
                    spHunter->find("Species\nTRex | Count: 2 | Total: 22000 lbs | "
                                   "Avg: 11000.0 lbs | Range: 10000-12000 lbs | "
                                   "Best: trex 12000 lbs\n") == 0u,
                "tbse: hunter species summary export");
    const auto zoneHunter = ctrl.exportHunterTrophyZoneSummaryText("ScoutBE");
    pp::require(zoneHunter.has_value() &&
                    zoneHunter->find("GreenBasin | Count: 1 |") != std::string::npos &&
                    zoneHunter->find("RedValley | Count: 1 |") != std::string::npos,
                "tbse: hunter zone summary export");
    const auto missionHunter = ctrl.exportHunterTrophyMissionSummaryText("ScoutBE");
    pp::require(missionHunter.has_value() &&
                    missionHunter->find("BigHunt | Count: 2 | Total: 22000 lbs |") !=
                        std::string::npos,
                "tbse: hunter mission summary export");
    const auto sexHunter = ctrl.exportHunterTrophySexSummaryText("ScoutBE");
    pp::require(sexHunter.has_value() &&
                    sexHunter->find("Female | Count: 1 |") != std::string::npos &&
                    sexHunter->find("Male | Count: 1 |") != std::string::npos,
                "tbse: hunter sex summary export");

    // Active profile untouched by named hunter queries.
    pp::require(ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "EmptyBE",
                "tbse: active profile untouched");

    // Backup snapshot preserves exports even after live ScoutBE is cleared.
    pp::require(store.backupProfile("ScoutBE", "snap_be"), "tbse: backup ScoutBE");
    scout.trophies.clear();
    pp::profile::saveProfileState(store, scout);

    pp::require(ctrl.exportHunterTrophySpeciesSummaryText("ScoutBE") ==
                    std::optional<std::string>("Trophy Species Summary\nNone\n"),
                "tbse: cleared live hunter export");
    const auto snapSp = ctrl.exportProfileBackupTrophySpeciesSummaryText("snap_be", "Snap Sp");
    pp::require(snapSp.has_value() &&
                    snapSp->find("Snap Sp\nTRex | Count: 2 |") == 0u,
                "tbse: backup species export preserved");
    const auto snapZone = ctrl.exportProfileBackupTrophyZoneSummaryText("snap_be");
    pp::require(snapZone.has_value() &&
                    snapZone->find("RedValley | Count: 1 |") != std::string::npos,
                "tbse: backup zone export preserved");
    const auto snapMission = ctrl.exportProfileBackupTrophyMissionSummaryText("snap_be");
    pp::require(snapMission.has_value() &&
                    snapMission->find("BigHunt | Count: 2 |") != std::string::npos,
                "tbse: backup mission export preserved");
    const auto snapSex = ctrl.exportProfileBackupTrophySexSummaryText("snap_be");
    pp::require(snapSex.has_value() &&
                    snapSex->find("Male | Count: 1 |") != std::string::npos,
                "tbse: backup sex export preserved");

    // Active exports after selecting updated ScoutBE live state.
    TrophyRecord t3;
    t3.species = "Troodon";
    t3.sex = "Male";
    t3.weight = 150;
    t3.missionName = "Mini";
    t3.mapName = "Basin";
    scout.trophies.push_back(std::move(t3));
    pp::profile::saveProfileState(store, scout);
    pp::require(ctrl.selectHunter("ScoutBE").ok, "tbse: select ScoutBE");
    pp::require(ctrl.exportActiveTrophyZoneSummaryText("Active Zones")->find("Basin | Count: 1 |") !=
                    std::string::npos,
                "tbse: active zone export");
    pp::require(ctrl.exportActiveTrophyMissionSummaryText("Active Missions")->find("Mini | Count: 1 |") !=
                    std::string::npos,
                "tbse: active mission export");
    pp::require(ctrl.exportActiveTrophySexSummaryText("Active Sexes")->find("Male | Count: 1 |") !=
                    std::string::npos,
                "tbse: active sex export");
}

void testMenuControllerTrophyBucketSnapshots() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;
    using pp::ui::TrophyBucketSnapshot;
    using pp::ui::TrophyRecord;
    using pp::ui::TrophyRoomGallery;

    // Value-safety check: snapshot survives destruction of TrophyRoomGallery.
    std::optional<TrophyBucketSnapshot> detached;
    {
        TrophyRecord r;
        r.species = "TRex";
        r.sex = "Male";
        r.weight = 9200;
        r.mapName = "Basin";
        r.missionName = "E1M1";
        const auto gallery = TrophyRoomGallery::build({r});
        detached = TrophyRoomGallery::findBucketSnapshotByKey(gallery.speciesSummaries(), "trex");
        pp::require(!TrophyRoomGallery::findBucketSnapshotByKey(gallery.speciesSummaries(), "   ").has_value(),
                    "tbs: blank query nullopt");
        pp::require(!TrophyRoomGallery::findBucketSnapshotByKey(gallery.speciesSummaries(), "Raptor").has_value(),
                    "tbs: missing query nullopt");
    }
    pp::require(detached.has_value(), "tbs: detached snapshot present");
    pp::require(detached->label == "TRex" && detached->stats.count == 1u &&
                    detached->stats.totalWeight == 9200 &&
                    detached->heaviest.has_value() &&
                    detached->heaviest->trophy.species == "TRex" &&
                    detached->lightest.has_value() &&
                    detached->lightest->trophy.weight == 9200,
                "tbs: detached snapshot fields intact");

    ScopedTempDir tmp("menus_saves_bucket_snapshots");
    const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // Inactive profile -> nullopt across all list and lookup helpers.
    pp::require(!ctrl.activeTrophySpeciesSummaries().has_value() &&
                    !ctrl.activeTrophyZoneSummaries().has_value() &&
                    !ctrl.activeTrophyMissionSummaries().has_value() &&
                    !ctrl.activeTrophySexSummaries().has_value() &&
                    !ctrl.findActiveTrophySpeciesSummary("TRex").has_value() &&
                    !ctrl.findActiveTrophyZoneSummary("Basin").has_value() &&
                    !ctrl.findActiveTrophyMissionSummary("E1M1").has_value() &&
                    !ctrl.findActiveTrophySexSummary("Male").has_value(),
                "tbs: inactive active helpers nullopt");

    // Missing/blank hunter and backup -> nullopt.
    pp::require(!ctrl.hunterTrophySpeciesSummaries("").has_value() &&
                    !ctrl.hunterTrophyZoneSummaries("   ").has_value() &&
                    !ctrl.findHunterTrophyMissionSummary("NoSuch", "E1M1").has_value() &&
                    !ctrl.findProfileBackupTrophySexSummary("NoSnap", "Male").has_value(),
                "tbs: missing/blank hunter and backup nullopt");

    // Empty active profile returns empty vector (not nullopt), lookup returns nullopt.
    pp::require(ctrl.createHunter("EmptyBS").ok, "tbs: create EmptyBS");
    const auto emptySpecies = ctrl.activeTrophySpeciesSummaries();
    pp::require(emptySpecies.has_value() && emptySpecies->empty(), "tbs: empty active species list");
    pp::require(!ctrl.findActiveTrophySpeciesSummary("TRex").has_value(), "tbs: empty active lookup nullopt");

    // Persist ScoutBS without making it active.
    HunterProfileState scout;
    scout.name = "ScoutBS";
    scout.credits = 400;
    {
        TrophyRecord t1;
        t1.species = "TRex";
        t1.sex = "Male";
        t1.weight = 10000;
        t1.mapName = "Crater";
        t1.missionName = "HuntA";
        scout.trophies.push_back(std::move(t1));

        TrophyRecord t2;
        t2.species = "TRex";
        t2.sex = "Female";
        t2.weight = 7000;
        t2.mapName = "Swamp";
        t2.missionName = "HuntB";
        scout.trophies.push_back(std::move(t2));
    }
    pp::profile::saveProfileState(store, scout);

    const auto hunterSpecies = ctrl.hunterTrophySpeciesSummaries("ScoutBS");
    pp::require(hunterSpecies.has_value() && hunterSpecies->size() == 1u &&
                    (*hunterSpecies)[0].stats.count == 2u &&
                    (*hunterSpecies)[0].stats.minWeight == 7000 &&
                    (*hunterSpecies)[0].stats.maxWeight == 10000,
                "tbs: hunter species summary list");

    const auto hunterZone = ctrl.findHunterTrophyZoneSummary("ScoutBS", "crater");
    pp::require(hunterZone.has_value() && hunterZone->label == "Crater" &&
                    hunterZone->heaviest.has_value() &&
                    hunterZone->heaviest->trophy.weight == 10000,
                "tbs: hunter zone lookup case-insensitive");

    const auto hunterMission = ctrl.findHunterTrophyMissionSummary("ScoutBS", "huntb");
    pp::require(hunterMission.has_value() && hunterMission->label == "HuntB" &&
                    hunterMission->stats.totalWeight == 7000,
                "tbs: hunter mission lookup");

    const auto hunterSex = ctrl.findHunterTrophySexSummary("ScoutBS", "FEMALE");
    pp::require(hunterSex.has_value() && hunterSex->label == "Female" &&
                    hunterSex->lightest.has_value() &&
                    hunterSex->lightest->trophy.weight == 7000,
                "tbs: hunter sex lookup");

    // Active profile remains unaffected (still EmptyBS).
    pp::require(ctrl.activeTrophyZoneSummaries()->empty(), "tbs: active isolated from hunter");

    // Snapshot ScoutBS to backup, clear live ScoutBS trophies, verify backup preserved.
    pp::require(store.backupProfile("ScoutBS", "SnapBS"), "tbs: backup ScoutBS");
    scout.trophies.clear();
    pp::profile::saveProfileState(store, scout);
    pp::require(ctrl.hunterTrophySpeciesSummaries("ScoutBS")->empty(), "tbs: live ScoutBS cleared");
    pp::require(ctrl.profileBackupTrophySpeciesSummaries("SnapBS")->size() == 1u,
                "tbs: backup species preserved");
    pp::require(ctrl.findProfileBackupTrophyZoneSummary("SnapBS", "Swamp").has_value() &&
                    ctrl.findProfileBackupTrophyMissionSummary("SnapBS", "HuntA").has_value() &&
                    ctrl.findProfileBackupTrophySexSummary("SnapBS", "Male").has_value(),
                "tbs: backup lookups preserved");

    // Select ScoutBS with a new trophy and verify active list & lookup helpers.
    TrophyRecord t3;
    t3.species = "Utahraptor";
    t3.sex = "Male";
    t3.weight = 1100;
    t3.mapName = "Basin";
    t3.missionName = "Mini";
    scout.trophies.push_back(std::move(t3));
    pp::profile::saveProfileState(store, scout);
    pp::require(ctrl.selectHunter("ScoutBS").ok, "tbs: select ScoutBS");
    pp::require(ctrl.activeTrophyZoneSummaries()->size() == 1u &&
                    ctrl.activeTrophyMissionSummaries()->size() == 1u &&
                    ctrl.activeTrophySexSummaries()->size() == 1u,
                "tbs: active lists populated");
    pp::require(ctrl.findActiveTrophySpeciesSummary("utahraptor").has_value() &&
                    ctrl.findActiveTrophyZoneSummary("basin").has_value() &&
                    ctrl.findActiveTrophyMissionSummary("mini").has_value() &&
                    ctrl.findActiveTrophySexSummary("male").has_value(),
                "tbs: active lookups populated");
}

void testTrophyBucketRankingAndExport() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;
    using pp::ui::TrophyBucketSortOrder;
    using pp::ui::TrophyRecord;
    using pp::ui::TrophyRoomGallery;

    // Verify sort order names and full 5-step wrap-around cycle.
    pp::require(pp::ui::bucketSortOrderName(TrophyBucketSortOrder::LabelAscending) == "Label",
                "tbr: LabelAscending name");
    pp::require(pp::ui::bucketSortOrderName(TrophyBucketSortOrder::CountDescending) == "Count",
                "tbr: CountDescending name");
    pp::require(pp::ui::bucketSortOrderName(TrophyBucketSortOrder::TotalWeightDescending) ==
                    "TotalWeight",
                "tbr: TotalWeightDescending name");
    pp::require(pp::ui::bucketSortOrderName(TrophyBucketSortOrder::AverageWeightDescending) ==
                    "AverageWeight",
                "tbr: AverageWeightDescending name");
    pp::require(pp::ui::bucketSortOrderName(TrophyBucketSortOrder::MaxWeightDescending) ==
                    "MaxWeight",
                "tbr: MaxWeightDescending name");
    auto ord = TrophyBucketSortOrder::LabelAscending;
    for (int i = 0; i < 5; ++i) {
        ord = pp::ui::nextBucketSortOrder(ord);
    }
    pp::require(ord == TrophyBucketSortOrder::LabelAscending,
                "tbr: nextBucketSortOrder wrap-around");

    // Empty export matches between summary and snapshot paths.
    pp::require(TrophyRoomGallery::exportBucketSnapshotText({}, "Empty") ==
                    TrophyRoomGallery::exportBucketSummaryText({}, "Empty"),
                "tbr: empty snapshot export matches summary export");
    pp::require(TrophyRoomGallery::exportBucketSnapshotText({}, "Empty") == "Empty\nNone\n",
                "tbr: empty snapshot export text");
    pp::require(!TrophyRoomGallery::topBucketSnapshot({}).has_value(),
                "tbr: topBucketSnapshot empty nullopt");

    auto makeTrophy = [](std::string species,
                         std::int32_t weight,
                         std::string sex,
                         std::string mission,
                         std::string mapName) {
        TrophyRecord t;
        t.species = std::move(species);
        t.weight = weight;
        t.sex = std::move(sex);
        t.missionName = std::move(mission);
        t.mapName = std::move(mapName);
        return t;
    };

    // Species counts: Raptor=3 (total 1200, avg 400, max 500),
    // Stego=2 (total 1400, avg 700, max 700), TRex=1 (total 1800, avg 1800, max 1800).
    const std::vector<TrophyRecord> trophies = {
        makeTrophy("Raptor", 300, "male", "Hunt A", "Zone1"),
        makeTrophy("Raptor", 500, "female", "Hunt A", "Zone1"),
        makeTrophy("Raptor", 400, "male", "Hunt B", "Zone2"),
        makeTrophy("TRex", 1800, "female", "Hunt C", "Zone2"),
        makeTrophy("Stego", 700, "male", "Hunt D", "Zone3"),
        makeTrophy("Stego", 700, "female", "Hunt D", "Zone3"),
    };
    const auto gallery = TrophyRoomGallery::build(trophies);
    const auto spBuckets = gallery.speciesSummaries();
    auto spSnaps = TrophyRoomGallery::snapshotBuckets(spBuckets);
    pp::require(TrophyRoomGallery::exportBucketSnapshotText(spSnaps, "Species") ==
                    TrophyRoomGallery::exportBucketSummaryText(spBuckets, "Species"),
                "tbr: snapshot export matches summary export byte-for-byte");

    TrophyRoomGallery::sortBucketSnapshots(spSnaps, TrophyBucketSortOrder::CountDescending);
    pp::require(spSnaps.size() == 3u && spSnaps[0].label == "Raptor" &&
                    spSnaps[1].label == "Stego" && spSnaps[2].label == "TRex",
                "tbr: CountDescending order");
    TrophyRoomGallery::sortBucketSnapshots(spSnaps, TrophyBucketSortOrder::TotalWeightDescending);
    pp::require(spSnaps[0].label == "TRex" && spSnaps[1].label == "Stego" &&
                    spSnaps[2].label == "Raptor",
                "tbr: TotalWeightDescending order");
    TrophyRoomGallery::sortBucketSnapshots(spSnaps, TrophyBucketSortOrder::AverageWeightDescending);
    pp::require(spSnaps[0].label == "TRex" && spSnaps[1].label == "Stego" &&
                    spSnaps[2].label == "Raptor",
                "tbr: AverageWeightDescending order");
    TrophyRoomGallery::sortBucketSnapshots(spSnaps, TrophyBucketSortOrder::MaxWeightDescending);
    pp::require(spSnaps[0].label == "TRex" && spSnaps[1].label == "Stego" &&
                    spSnaps[2].label == "Raptor",
                "tbr: MaxWeightDescending order");
    TrophyRoomGallery::sortBucketSnapshots(spSnaps, TrophyBucketSortOrder::LabelAscending);
    pp::require(spSnaps[0].label == "Raptor" && spSnaps[1].label == "Stego" &&
                    spSnaps[2].label == "TRex",
                "tbr: LabelAscending order");

    // Tie-breaking check: male=3 vs female=3 -> alphabetical key ("female" < "male").
    const auto topSex = TrophyRoomGallery::topBucketSnapshot(
        gallery.sexSummaries(), TrophyBucketSortOrder::CountDescending);
    pp::require(topSex.has_value() && topSex->key == "female",
                "tbr: tied CountDescending breaks ties by key ascending");

    ScopedTempDir tmp("menus_saves_bucket_ranking");
    const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // Inactive/missing/blank guards.
    pp::require(!ctrl.rankedActiveTrophySpeciesSummaries().has_value() &&
                    !ctrl.rankedActiveTrophyZoneSummaries().has_value() &&
                    !ctrl.rankedActiveTrophyMissionSummaries().has_value() &&
                    !ctrl.rankedActiveTrophySexSummaries().has_value() &&
                    !ctrl.topActiveTrophySpeciesSummary().has_value() &&
                    !ctrl.topActiveTrophyZoneSummary().has_value() &&
                    !ctrl.topActiveTrophyMissionSummary().has_value() &&
                    !ctrl.topActiveTrophySexSummary().has_value(),
                "tbr: inactive ranked/top helpers nullopt");
    pp::require(!ctrl.rankedHunterTrophyZoneSummaries("   ").has_value() &&
                    !ctrl.topProfileBackupTrophyMissionSummary("missing").has_value(),
                "tbr: blank/missing hunter and backup nullopt");

    pp::require(ctrl.createHunter("Ranker").ok, "tbr: create Ranker");
    ctrl.flow().activeProfile()->trophies = trophies;
    pp::profile::saveProfileState(store, *ctrl.flow().activeProfile());
    pp::require(store.backupProfile("Ranker", "snap_v1"), "tbr: backup Ranker");

    const auto activeRankedSp =
        ctrl.rankedActiveTrophySpeciesSummaries(TrophyBucketSortOrder::TotalWeightDescending);
    pp::require(activeRankedSp.has_value() && activeRankedSp->size() == 3u &&
                    (*activeRankedSp)[0].label == "TRex",
                "tbr: rankedActiveTrophySpeciesSummaries");
    const auto hunterTopZone =
        ctrl.topHunterTrophyZoneSummary("Ranker", TrophyBucketSortOrder::MaxWeightDescending);
    pp::require(hunterTopZone.has_value() && hunterTopZone->label == "Zone2" &&
                    hunterTopZone->stats.maxWeight == 1800,
                "tbr: topHunterTrophyZoneSummary");
    const auto backupRankedMission = ctrl.rankedProfileBackupTrophyMissionSummaries(
        "snap_v1", TrophyBucketSortOrder::CountDescending);
    pp::require(backupRankedMission.has_value() && backupRankedMission->size() == 4u &&
                    (*backupRankedMission)[0].label == "Hunt A" &&
                    (*backupRankedMission)[1].label == "Hunt D",
                "tbr: rankedProfileBackupTrophyMissionSummaries tie-break");
    const auto backupTopSex = ctrl.topProfileBackupTrophySexSummary(
        "snap_v1", TrophyBucketSortOrder::TotalWeightDescending);
    pp::require(backupTopSex.has_value() && backupTopSex->key == "female" &&
                    backupTopSex->stats.totalWeight == 3000,
                "tbr: topProfileBackupTrophySexSummary");

    // Clear live profile trophies and confirm backup snapshot remains isolated.
    HunterProfileState cleared = *ctrl.flow().activeProfile();
    cleared.trophies.clear();
    pp::profile::saveProfileState(store, cleared);
    pp::require(ctrl.selectHunter("Ranker").ok, "tbr: reselect cleared Ranker");
    pp::require(!ctrl.topActiveTrophySexSummary().has_value(),
                "tbr: topActiveTrophySexSummary nullopt when empty");
    const auto backupTopSpAfter = ctrl.topProfileBackupTrophySpeciesSummary(
        "snap_v1", TrophyBucketSortOrder::CountDescending);
    pp::require(backupTopSpAfter.has_value() && backupTopSpAfter->label == "Raptor",
                "tbr: backup top species preserved after clearing live profile");
}

void testTrophyBucketTopNAndRankedExport() {
    using namespace pp::ui;

    // Empty and whitespace-only species normalize sign asset keys to "ssm:trophy_sign_unknown".
    std::vector<TrophyRecord> blankSpecies;
    {
        TrophyRecord t;
        t.species = "";
        t.sex = "male";
        t.weight = 100;
        t.mapName = "ZoneA";
        t.missionName = "M1";
        blankSpecies.push_back(t);
    }
    {
        TrophyRecord t;
        t.species = "   ";
        t.sex = "female";
        t.weight = 150;
        t.mapName = "ZoneA";
        t.missionName = "M1";
        blankSpecies.push_back(t);
    }
    const auto blankGallery = TrophyRoomGallery::build(blankSpecies);
    pp::require(blankGallery.signs().size() == 2u, "tbtn: blankGallery size");
    pp::require(blankGallery.signs()[0].signAssetKey == "ssm:trophy_sign_unknown",
                "tbtn: empty species signAssetKey normalized");
    pp::require(blankGallery.signs()[1].signAssetKey == "ssm:trophy_sign_unknown",
                "tbtn: whitespace species signAssetKey normalized");

    const auto emptyGallery = TrophyRoomGallery::build({});
    pp::require(TrophyRoomGallery::takeTopBucketSnapshots(
                    emptyGallery.speciesSummaries(), 3u,
                    TrophyBucketSortOrder::CountDescending)
                    .empty(),
                "tbtn: empty gallery takeTopBucketSnapshots");
    pp::require(TrophyRoomGallery::exportRankedBucketSummaryText(
                    emptyGallery.speciesSummaries(),
                    TrophyBucketSortOrder::CountDescending, "Ranked") == "Ranked\nNone\n",
                "tbtn: empty gallery exportRankedBucketSummaryText");

    std::vector<TrophyRecord> records;
    auto add = [&](std::string sp, std::string sex, std::int32_t w,
                   std::string zone, std::string mission) {
        TrophyRecord t;
        t.species = std::move(sp);
        t.sex = std::move(sex);
        t.weight = w;
        t.mapName = std::move(zone);
        t.missionName = std::move(mission);
        records.push_back(std::move(t));
    };
    add("Raptor", "male", 400, "Jungle", "Hunt1");
    add("Raptor", "male", 600, "Jungle", "Hunt2");
    add("TRex", "female", 3000, "Swamp", "Hunt1");
    add("Stego", "male", 1200, "Plains", "Hunt3");

    const auto gallery = TrophyRoomGallery::build(records);
    const auto spBuckets = gallery.speciesSummaries();
    pp::require(TrophyRoomGallery::takeTopBucketSnapshots(
                    spBuckets, 0u, TrophyBucketSortOrder::CountDescending)
                    .empty(),
                "tbtn: maxCount=0 returns empty");
    const auto top2Count = TrophyRoomGallery::takeTopBucketSnapshots(
        spBuckets, 2u, TrophyBucketSortOrder::CountDescending);
    pp::require(top2Count.size() == 2u && top2Count[0].label == "Raptor" &&
                    top2Count[1].label == "Stego",
                "tbtn: top2 CountDescending with key tie-break");
    const auto top10 = TrophyRoomGallery::takeTopBucketSnapshots(
        spBuckets, 10u, TrophyBucketSortOrder::MaxWeightDescending);
    pp::require(top10.size() == 3u && top10[0].label == "TRex" &&
                    top10[1].label == "Stego" && top10[2].label == "Raptor",
                "tbtn: oversized maxCount returns all sorted");

    auto expectedSnaps = TrophyRoomGallery::snapshotBuckets(spBuckets);
    TrophyRoomGallery::sortBucketSnapshots(
        expectedSnaps, TrophyBucketSortOrder::TotalWeightDescending);
    pp::require(TrophyRoomGallery::exportRankedBucketSummaryText(
                    spBuckets, TrophyBucketSortOrder::TotalWeightDescending, "Top Species") ==
                    TrophyRoomGallery::exportBucketSnapshotText(expectedSnaps, "Top Species"),
                "tbtn: exportRankedBucketSummaryText matches sort+export");

    // MenuController integration with active, hunter, and backup snapshot.
    ScopedTempDir tmp("trophy_bucket_topn_ranked");
    const pp::profile::SandboxRoot root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    pp::profile::SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    pp::require(!ctrl.topActiveTrophySpeciesSummaries(2u).has_value(),
                "tbtn: inactive topActiveTrophySpeciesSummaries nullopt");
    pp::require(!ctrl.exportRankedActiveTrophySpeciesSummaryText().has_value(),
                "tbtn: inactive exportRankedActiveTrophySpeciesSummaryText nullopt");
    pp::require(!ctrl.topHunterTrophyZoneSummaries("   ", 2u).has_value(),
                "tbtn: blank hunter topHunterTrophyZoneSummaries nullopt");
    pp::require(!ctrl.exportRankedHunterTrophyMissionSummaryText("NoSuch").has_value(),
                "tbtn: missing hunter exportRankedHunterTrophyMissionSummaryText nullopt");
    pp::require(!ctrl.topProfileBackupTrophySexSummaries("   ", 1u).has_value(),
                "tbtn: blank backup topProfileBackupTrophySexSummaries nullopt");
    pp::require(!ctrl.exportRankedProfileBackupTrophySexSummaryText("missing").has_value(),
                "tbtn: missing backup exportRankedProfileBackupTrophySexSummaryText nullopt");

    pp::require(ctrl.createHunter("TopN").ok, "tbtn: create TopN");
    HunterProfileState st = *ctrl.flow().activeProfile();
    st.trophies = records;
    pp::profile::saveProfileState(store, st);
    pp::require(ctrl.selectHunter("TopN").ok, "tbtn: select TopN");
    pp::require(store.backupProfile("TopN", "snap_topn"), "tbtn: backup snap_topn");

    const auto actTopSp = ctrl.topActiveTrophySpeciesSummaries(
        2u, TrophyBucketSortOrder::TotalWeightDescending);
    pp::require(actTopSp.has_value() && actTopSp->size() == 2u &&
                    (*actTopSp)[0].label == "TRex" && (*actTopSp)[1].label == "Stego",
                "tbtn: topActiveTrophySpeciesSummaries");
    const auto huntTopZn = ctrl.topHunterTrophyZoneSummaries(
        "TopN", 2u, TrophyBucketSortOrder::CountDescending);
    pp::require(huntTopZn.has_value() && huntTopZn->size() == 2u &&
                    (*huntTopZn)[0].label == "Jungle" && (*huntTopZn)[1].label == "Plains",
                "tbtn: topHunterTrophyZoneSummaries");
    const auto actTopMis = ctrl.topActiveTrophyMissionSummaries(
        1u, TrophyBucketSortOrder::CountDescending);
    pp::require(actTopMis.has_value() && actTopMis->size() == 1u &&
                    (*actTopMis)[0].label == "Hunt1",
                "tbtn: topActiveTrophyMissionSummaries");
    const auto huntTopSex = ctrl.topHunterTrophySexSummaries(
        "TopN", 1u, TrophyBucketSortOrder::TotalWeightDescending);
    pp::require(huntTopSex.has_value() && huntTopSex->size() == 1u &&
                    (*huntTopSex)[0].key == "female",
                "tbtn: topHunterTrophySexSummaries");

    const auto actExpSp = ctrl.exportRankedActiveTrophySpeciesSummaryText(
        TrophyBucketSortOrder::TotalWeightDescending, "Species");
    pp::require(actExpSp.has_value() &&
                    *actExpSp == TrophyRoomGallery::exportRankedBucketSummaryText(
                                     spBuckets, TrophyBucketSortOrder::TotalWeightDescending,
                                     "Species"),
                "tbtn: exportRankedActiveTrophySpeciesSummaryText");
    const auto huntExpZn = ctrl.exportRankedHunterTrophyZoneSummaryText(
        "TopN", TrophyBucketSortOrder::CountDescending, "Zones");
    pp::require(huntExpZn.has_value() &&
                    huntExpZn->find("Zones\nJungle |") == 0u,
                "tbtn: exportRankedHunterTrophyZoneSummaryText");
    const auto actExpMis = ctrl.exportRankedActiveTrophyMissionSummaryText(
        TrophyBucketSortOrder::LabelAscending, "Missions");
    pp::require(actExpMis.has_value() &&
                    actExpMis->find("Missions\nHunt1 |") == 0u,
                "tbtn: exportRankedActiveTrophyMissionSummaryText");
    const auto huntExpSex = ctrl.exportRankedHunterTrophySexSummaryText(
        "TopN", TrophyBucketSortOrder::TotalWeightDescending, "Sex");
    pp::require(huntExpSex.has_value() &&
                    huntExpSex->find("Sex\nfemale |") == 0u,
                "tbtn: exportRankedHunterTrophySexSummaryText");

    // Clear live profile trophies and verify backup helpers remain isolated.
    HunterProfileState cleared = *ctrl.flow().activeProfile();
    cleared.trophies.clear();
    pp::profile::saveProfileState(store, cleared);
    pp::require(ctrl.selectHunter("TopN").ok, "tbtn: reselect cleared TopN");
    pp::require(ctrl.exportRankedActiveTrophySpeciesSummaryText(
                    TrophyBucketSortOrder::CountDescending, "Species") ==
                    std::optional<std::string>("Species\nNone\n"),
                "tbtn: cleared active export is None");
    const auto backupTopSp = ctrl.topProfileBackupTrophySpeciesSummaries(
        "snap_topn", 2u, TrophyBucketSortOrder::MaxWeightDescending);
    pp::require(backupTopSp.has_value() && backupTopSp->size() == 2u &&
                    (*backupTopSp)[0].label == "TRex",
                "tbtn: backup top species isolated");
    const auto backupExpMis = ctrl.exportRankedProfileBackupTrophyMissionSummaryText(
        "snap_topn", TrophyBucketSortOrder::CountDescending, "Backup Missions");
    pp::require(backupExpMis.has_value() &&
                    backupExpMis->find("Backup Missions\nHunt1 |") == 0u,
                "tbtn: backup ranked mission export isolated");
}

void testTrophyBucketTopExportAndBlankSpeciesKeyNormalization() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;
    using pp::ui::TrophyBucketSortOrder;
    using pp::ui::TrophyRecord;
    using pp::ui::TrophyRoomGallery;

    // Empty and whitespace-only species should merge into a single "unknown"
    // species bucket with matching speciesCount() and personal-best tracking.
    std::vector<TrophyRecord> blankRecords;
    auto addRec = [&](std::string sp, std::int32_t w,
                      std::string sex, std::string mission, std::string zone) {
        TrophyRecord t;
        t.species = std::move(sp);
        t.weight = w;
        t.sex = std::move(sex);
        t.missionName = std::move(mission);
        t.mapName = std::move(zone);
        blankRecords.push_back(std::move(t));
    };
    addRec("", 150, "male", "Hunt1", "Jungle");
    addRec("   ", 420, "female", "Hunt1", "Jungle");
    addRec("Raptor", 300, "male", "Hunt2", "Plains");
    addRec("Stego", 900, "female", "Hunt2", "Marsh");
    const auto blankGallery = TrophyRoomGallery::build(blankRecords);
    const auto spBuckets = blankGallery.speciesSummaries();
    pp::require(blankGallery.speciesCount() == spBuckets.size() &&
                    blankGallery.speciesCount() == 3u,
                "tbte: blank and whitespace species merge into single unknown species count");
    const auto* b0 = blankGallery.findBySlot(0u);
    const auto* b1 = blankGallery.findBySlot(1u);
    pp::require(b0 != nullptr && b1 != nullptr &&
                    b0->signAssetKey == "ssm:trophy_sign_unknown" &&
                    b1->signAssetKey == "ssm:trophy_sign_unknown" &&
                    !b0->isPersonalBestForSpecies && b1->isPersonalBestForSpecies,
                "tbte: blank and whitespace species share personal-best and sign key");

    // TrophyRoomGallery::exportTopBucketSummaryText edge cases.
    pp::require(TrophyRoomGallery::exportTopBucketSummaryText({}, 2u,
                    TrophyBucketSortOrder::CountDescending, "Top") == "Top\nNone\n",
                "tbte: empty buckets export None");
    pp::require(TrophyRoomGallery::exportTopBucketSummaryText(spBuckets, 0u,
                    TrophyBucketSortOrder::CountDescending, "Top") == "Top\nNone\n",
                "tbte: maxCount 0 exports None");
    const std::string topTwoText = TrophyRoomGallery::exportTopBucketSummaryText(
        spBuckets, 2u, TrophyBucketSortOrder::MaxWeightDescending, "Top 2");
    pp::require(topTwoText.find("Top 2\nStego |") == 0u &&
                    topTwoText.find("\nUnknown |") != std::string::npos &&
                    topTwoText.find("Raptor") == std::string::npos,
                "tbte: top 2 sorted by MaxWeightDescending includes Stego and Unknown only");
    const std::string allText = TrophyRoomGallery::exportTopBucketSummaryText(
        spBuckets, 99u, TrophyBucketSortOrder::LabelAscending, "All");
    pp::require(allText == TrophyRoomGallery::exportRankedBucketSummaryText(
                               spBuckets, TrophyBucketSortOrder::LabelAscending, "All"),
                "tbte: oversized maxCount matches exportRankedBucketSummaryText");

    ScopedTempDir tmp("trophy_bucket_top_export");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const SandboxProfileStore store(root);
    const CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // Inactive/missing/blank guards.
    pp::require(!ctrl.exportTopActiveTrophySpeciesSummaryText(2u).has_value(),
                "tbte: inactive exportTopActiveTrophySpeciesSummaryText nullopt");
    pp::require(!ctrl.exportTopHunterTrophyZoneSummaryText("   ", 2u).has_value(),
                "tbte: blank hunter exportTopHunterTrophyZoneSummaryText nullopt");
    pp::require(!ctrl.exportTopHunterTrophyMissionSummaryText("NoSuch", 2u).has_value(),
                "tbte: missing hunter exportTopHunterTrophyMissionSummaryText nullopt");
    pp::require(!ctrl.exportTopProfileBackupTrophySexSummaryText("   ", 2u).has_value(),
                "tbte: blank backup exportTopProfileBackupTrophySexSummaryText nullopt");
    pp::require(!ctrl.exportTopProfileBackupTrophySpeciesSummaryText("missing", 2u).has_value(),
                "tbte: missing backup exportTopProfileBackupTrophySpeciesSummaryText nullopt");

    pp::require(ctrl.createHunter("TopExp").ok, "tbte: create TopExp");
    std::vector<TrophyRecord> persistedRecords;
    auto addPersisted = [&](std::string sp, std::int32_t w,
                            std::string sex, std::string mission, std::string zone) {
        TrophyRecord t;
        t.species = std::move(sp);
        t.weight = w;
        t.sex = std::move(sex);
        t.missionName = std::move(mission);
        t.mapName = std::move(zone);
        persistedRecords.push_back(std::move(t));
    };
    addPersisted("TRex", 1500, "female", "Hunt1", "Jungle");
    addPersisted("TRex", 1100, "male", "Hunt1", "Jungle");
    addPersisted("Raptor", 300, "male", "Hunt2", "Plains");
    addPersisted("Stego", 900, "female", "Hunt2", "Marsh");
    const auto persistedGallery = TrophyRoomGallery::build(persistedRecords);
    const auto persistedSpBuckets = persistedGallery.speciesSummaries();
    const std::string expectedPersistedTop2 = TrophyRoomGallery::exportTopBucketSummaryText(
        persistedSpBuckets, 2u, TrophyBucketSortOrder::MaxWeightDescending, "Top 2");

    HunterProfileState st = *ctrl.flow().activeProfile();
    st.trophies = persistedRecords;
    pp::profile::saveProfileState(store, st);
    pp::require(ctrl.selectHunter("TopExp").ok, "tbte: select TopExp");
    pp::require(store.backupProfile("TopExp", "snap_topexp"), "tbte: backup snap_topexp");

    const auto actSp = ctrl.exportTopActiveTrophySpeciesSummaryText(
        2u, TrophyBucketSortOrder::MaxWeightDescending, "Top 2");
    pp::require(actSp.has_value() && *actSp == expectedPersistedTop2,
                "tbte: exportTopActiveTrophySpeciesSummaryText matches gallery");
    const auto huntZn = ctrl.exportTopHunterTrophyZoneSummaryText(
        "TopExp", 1u, TrophyBucketSortOrder::CountDescending, "Top Zone");
    pp::require(huntZn.has_value() &&
                    huntZn->find("Top Zone\nJungle |") == 0u &&
                    huntZn->find("Plains") == std::string::npos,
                "tbte: exportTopHunterTrophyZoneSummaryText returns Jungle only");
    const auto actMis = ctrl.exportTopActiveTrophyMissionSummaryText(
        1u, TrophyBucketSortOrder::TotalWeightDescending, "Top Mission");
    pp::require(actMis.has_value() &&
                    actMis->find("Top Mission\nHunt1 |") == 0u &&
                    actMis->find("Hunt2") == std::string::npos,
                "tbte: exportTopActiveTrophyMissionSummaryText returns Hunt1 only");
    const auto huntSex = ctrl.exportTopHunterTrophySexSummaryText(
        "TopExp", 1u, TrophyBucketSortOrder::TotalWeightDescending, "Top Sex");
    pp::require(huntSex.has_value() &&
                    huntSex->find("Top Sex\nfemale |") == 0u &&
                    huntSex->find("\nmale |") == std::string::npos,
                "tbte: exportTopHunterTrophySexSummaryText returns female only");

    // Clear live profile trophies and verify backup isolation.
    HunterProfileState cleared = *ctrl.flow().activeProfile();
    cleared.trophies.clear();
    pp::profile::saveProfileState(store, cleared);
    pp::require(ctrl.selectHunter("TopExp").ok, "tbte: reselect cleared TopExp");
    pp::require(ctrl.exportTopActiveTrophySpeciesSummaryText(
                    2u, TrophyBucketSortOrder::CountDescending, "Top") ==
                    std::optional<std::string>("Top\nNone\n"),
                "tbte: cleared active top export is None");
    const auto backupSp = ctrl.exportTopProfileBackupTrophySpeciesSummaryText(
        "snap_topexp", 2u, TrophyBucketSortOrder::MaxWeightDescending, "Top 2");
    pp::require(backupSp.has_value() && *backupSp == expectedPersistedTop2,
                "tbte: backup top species export isolated");
    const auto backupZn = ctrl.exportTopProfileBackupTrophyZoneSummaryText(
        "snap_topexp", 1u, TrophyBucketSortOrder::CountDescending, "Top Zone");
    pp::require(backupZn.has_value() && backupZn->find("Top Zone\nJungle |") == 0u,
                "tbte: backup top zone export isolated");
    const auto backupMis = ctrl.exportTopProfileBackupTrophyMissionSummaryText(
        "snap_topexp", 1u, TrophyBucketSortOrder::TotalWeightDescending, "Top Mission");
    pp::require(backupMis.has_value() && backupMis->find("Top Mission\nHunt1 |") == 0u,
                "tbte: backup top mission export isolated");
    const auto backupSex = ctrl.exportTopProfileBackupTrophySexSummaryText(
        "snap_topexp", 1u, TrophyBucketSortOrder::TotalWeightDescending, "Top Sex");
    pp::require(backupSex.has_value() && backupSex->find("Top Sex\nfemale |") == 0u,
                "tbte: backup top sex export isolated");
}

void testBlankSpeciesActorNameSortAndWeaponDisplayFallback() {
    using pp::ui::CareerCatalog;
    using pp::ui::MenuController;
    using pp::ui::TrophyRecord;
    using pp::ui::TrophyRoomGallery;
    using pp::ui::TrophySortOrder;

    // 1. Blank and whitespace-only species produce "Trophy-Unknown-<i>" actor names
    //    and sort consistently with explicit "Unknown" under SpeciesAscending.
    std::vector<TrophyRecord> trophies;
    trophies.push_back({"Zebra", "male", 100, "Plains", "H1"});
    trophies.push_back({"", "female", 250, "Swamp", "H2"});
    trophies.push_back({"   ", "male", 400, "Swamp", "H3"});
    trophies.push_back({"Unknown", "female", 300, "Swamp", "H4"});
    trophies.push_back({"Alpha", "male", 500, "Jungle", "H5"});

    const TrophyRoomGallery gallery = TrophyRoomGallery::build(trophies);
    pp::require(gallery.speciesCount() == 3u,
                "bsan: blank/whitespace/Unknown share one species bucket");
    pp::require(gallery.signs()[1].actorName == "Trophy-Unknown-1",
                "bsan: empty species actorName uses Unknown");
    pp::require(gallery.signs()[2].actorName == "Trophy-Unknown-2",
                "bsan: whitespace species actorName uses Unknown");
    pp::require(gallery.findByActor("Trophy-Unknown-1") == &gallery.signs()[1],
                "bsan: findByActor finds Trophy-Unknown-1");
    pp::require(gallery.findByActor("Trophy-Unknown-2") == &gallery.signs()[2],
                "bsan: findByActor finds Trophy-Unknown-2");
    pp::require(gallery.signs()[2].isPersonalBestForSpecies,
                "bsan: heaviest blank/whitespace/Unknown trophy wins PB");

    const auto card = gallery.buildInfoCardByActor("Trophy-Unknown-2");
    pp::require(card.has_value() && card->title == "Unknown (Personal Best)",
                "bsan: info card for Trophy-Unknown-2 titles Unknown (Personal Best)");

    const auto sorted = gallery.sortedSigns(TrophySortOrder::SpeciesAscending);
    pp::require(sorted.size() == 5u, "bsan: sorted size is 5");
    pp::require(sorted[0]->slotIndex == 4u, "bsan: Alpha comes first");
    pp::require(sorted[1]->slotIndex == 2u, "bsan: Unknown 400 lbs comes first in unknown group");
    pp::require(sorted[2]->slotIndex == 3u, "bsan: Unknown 300 lbs comes second in unknown group");
    pp::require(sorted[3]->slotIndex == 1u, "bsan: Unknown 250 lbs comes third in unknown group");
    pp::require(sorted[4]->slotIndex == 0u, "bsan: Zebra comes last");

    // 2. Active species summary view model merges blank/whitespace/Unknown cleanly.
    ScopedTempDir tmp("blank_species_actor_name");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    const pp::profile::SandboxProfileStore store(root);
    const CareerCatalog catalog;
    MenuController ctrl(store, catalog);
    pp::require(ctrl.createHunter("BlankActor").ok, "bsan: createHunter BlankActor");
    ctrl.flow().activeProfile()->trophies = trophies;
    const auto vm = ctrl.buildActiveTrophySpeciesSummaryViewModel();
    pp::require(vm.has_value() && vm->rows.size() == 3u,
                "bsan: species summary VM has 3 merged rows");
    const auto* unknownRow = vm->findRow("unknown");
    pp::require(unknownRow != nullptr && unknownRow->badge == "3x" &&
                    unknownRow->value == "400 lbs",
                "bsan: unknown summary row reports 3x and 400 lbs best");

    // 3. CareerCatalog::build() falls back to projectile id when ui.displayName is blank.
    pp::MissionScript missions;
    pp::ProjectileScript projectiles;
    pp::ProjectileSpec wBlank;
    wBlank.id = "DartGunX";
    wBlank.ui.hasUiMetadata = true;
    wBlank.ui.displayName = "   ";
    projectiles.projectiles.push_back(wBlank);
    pp::ProjectileSpec wNamed;
    wNamed.id = "RifleY";
    wNamed.ui.hasUiMetadata = true;
    wNamed.ui.displayName = "Heavy Rifle";
    projectiles.projectiles.push_back(wNamed);
    pp::EquipmentScript equip;

    const CareerCatalog built = CareerCatalog::build(missions, projectiles, equip);
    pp::require(built.weapons.size() == 2u, "bsan: built 2 weapons");
    pp::require(built.weapons[0].displayName == "DartGunX",
                "bsan: blank weapon displayName falls back to id");
    pp::require(built.weapons[1].displayName == "Heavy Rifle",
                "bsan: non-blank weapon displayName preserved");
}

void testUnknownBucketQueryConsistencyAndStoreAssets() {
    using namespace pp::ui;

    TrophyRecord blankAll;
    blankAll.species = "   ";
    blankAll.sex = "\t";
    blankAll.weight = 300;
    blankAll.missionName = "  ";
    blankAll.mapName = "";

    TrophyRecord explicitUnknown;
    explicitUnknown.species = "Unknown";
    explicitUnknown.sex = "unknown";
    explicitUnknown.weight = 500;
    explicitUnknown.missionName = "Unknown";
    explicitUnknown.mapName = "Unknown";

    TrophyRecord named;
    named.species = "Utahraptor";
    named.sex = "male";
    named.weight = 800;
    named.missionName = "Hunt1";
    named.mapName = "ZoneA";

    const TrophyRoomGallery gallery =
        TrophyRoomGallery::build({blankAll, explicitUnknown, named});

    // Species stats / signs / extremes treat blank/whitespace identically to "unknown".
    const TrophyWeightStats spStats = gallery.weightStatsForSpecies("UNKNOWN");
    pp::require(spStats.count == 2u && spStats.totalWeight == 800 &&
                    spStats.minWeight == 300 && spStats.maxWeight == 500,
                "ubq: weightStatsForSpecies includes blank and explicit unknown");
    pp::require(gallery.signsForSpecies("unknown").size() == 2u,
                "ubq: signsForSpecies includes blank and explicit unknown");
    const TrophyRoomSign* heaviestUnk = gallery.heaviestForSpecies("Unknown");
    const TrophyRoomSign* lightestUnk = gallery.lightestForSpecies("unknown");
    pp::require(heaviestUnk != nullptr && heaviestUnk->trophy.weight == 500,
                "ubq: heaviestForSpecies finds explicit unknown");
    pp::require(lightestUnk != nullptr && lightestUnk->trophy.weight == 300,
                "ubq: lightestForSpecies finds blank species");

    // Zone / Mission / Sex stats and sign queries treat blank/whitespace as "unknown".
    pp::require(gallery.weightStatsForZone("unknown").count == 2u,
                "ubq: weightStatsForZone includes blank zone");
    pp::require(gallery.signsForZone("UNKNOWN").size() == 2u,
                "ubq: signsForZone includes blank zone");
    pp::require(gallery.weightStatsForMission("unknown").count == 2u,
                "ubq: weightStatsForMission includes blank mission");
    pp::require(gallery.signsForMission("Unknown").size() == 2u,
                "ubq: signsForMission includes blank mission");
    pp::require(gallery.weightStatsForSex("unknown").count == 2u,
                "ubq: weightStatsForSex includes blank sex");

    // filter() matches blank species and blank sex when queried with "unknown".
    pp::require(gallery.filter("unknown", "UNKNOWN").size() == 2u,
                "ubq: filter matches blank+explicit unknown species and sex");
    pp::require(gallery.filter("unknown", "unknown", 400).size() == 1u,
                "ubq: filter applies minWeight with unknown species/sex");
    pp::require(!gallery.exportFilteredInfoText(TrophySortOrder::WeightDescending,
                                                "unknown", "unknown").empty(),
                "ubq: exportFilteredInfoText outputs unknown matches");

    // buildInfoCard normalizes blank species to "Unknown".
    const auto card = gallery.buildInfoCard(0u);
    pp::require(card.has_value() && card->species == "Unknown" &&
                    card->sexLabel == "unknown",
                "ubq: buildInfoCard normalizes blank species and sex");

    // StoreAssetReport::find guards blank/whitespace queries; ASCII normalization works.
    const std::unordered_set<std::string> index = {
        detail::store_assets::normalizeAssetKey("Weapons/Rifle_01.ssm"),
        detail::store_assets::basenameLower("weapons/rifle_01.ssm"),
    };
    StoreItem item;
    item.kind = StoreItem::Kind::Weapon;
    item.id = "Rifle01";
    item.ssmSource = "  SSM:WEAPONS\\RIFLE_01.SSM  ";

    StoreAssetReport report;
    report.checks.push_back(validateStoreItemAssets(item, index));
    pp::require(report.find("") == nullptr && report.find("   ") == nullptr,
                "ubq: StoreAssetReport::find rejects blank queries");
    const StoreAssetCheck* found = report.find("rifle01");
    pp::require(found != nullptr && found->sourceFound && found->ok(),
                "ubq: StoreAssetReport matches ASCII-normalized ssm path");
}

void testAsciiCaseAndDinopediaParentTrimming() {
    // sandbox_io ASCII-only lowercasing preserves high-bit bytes untouched.
    pp::require(pp::profile::detail::toLowerAscii("AbC_\xC0\xE9Z") == "abc_\xC0\xE9z",
                "ascii: sandbox_io toLowerAscii folds ASCII only");
    pp::require(pp::profile::detail::normalizeSlashesLower("A\\B\\C_\xC0.TXT") == "a/b/c_\xC0.txt",
                "ascii: sandbox_io normalizeSlashesLower folds ASCII and slashes only");

    // Dinopedia resolves multi-level Carnivore inheritance, handles empty parent after ':',
    // and matches ASCII case-insensitively while rejecting blank queries.
    const char* sss = R"(
object PredBase:Carnivore
{
    set NumLegs 2
}
object TestRex:PredBase
{
    set Desc "Trimmed predator"
    set Weight "1000:1200:1500:1800:1000:1200:1500:1800"
}
object TestHerb:Herbivore
{
    set Desc "Trimmed herbivore"
}
object BlankParent:
{
    set Desc "Blank parent group"
}
)";
    const auto cat = pp::ui::DinopediaCatalog::buildFromSss(sss);
    const auto* rex = cat.find("TESTREX");
    pp::require(rex != nullptr && rex->speciesName == "TestRex" && rex->parentGroup == "PredBase" &&
                    rex->isCarnivore && rex->numLegs == 2 && rex->weightLbs.valid,
                "ascii: dinopedia trims Name:Parent and resolves multi-level Carnivore inheritance");
    const auto* herb = cat.find("testherb");
    pp::require(herb != nullptr && herb->speciesName == "TestHerb" &&
                    herb->parentGroup == "Herbivore" && !herb->isCarnivore,
                "ascii: dinopedia trims Herbivore parent and stays non-carnivore");
    const auto* blankParent = cat.find("blankparent");
    pp::require(blankParent != nullptr && blankParent->speciesName == "BlankParent" &&
                    blankParent->parentGroup.empty() && !blankParent->isCarnivore,
                "ascii: dinopedia trims whitespace-only parent to empty");
    pp::require(cat.find("") == nullptr && cat.find("   ") == nullptr,
                "ascii: dinopedia find rejects blank/whitespace queries");
}

void testAsciiWhitespaceHelpers() {
    // sandbox_io: only ASCII whitespace counts as blank; high-bit bytes like NBSP (0xA0) do not.
    pp::require(!pp::profile::detail::hasNonWhitespace(" \t\r\n\v\f"),
                "ascii-ws: sandbox_io treats all ASCII whitespace as blank");
    pp::require(pp::profile::detail::hasNonWhitespace("\xA0"),
                "ascii-ws: sandbox_io does not treat high-bit byte 0xA0 as ASCII whitespace");

    // store_assets: trimAscii and normalizeAssetKey trim ASCII whitespace only.
    pp::require(pp::ui::detail::store_assets::trimAscii(" \t\nssm:Gun.ssm\r\v\f ") == "ssm:Gun.ssm",
                "ascii-ws: store_assets trims ASCII whitespace");
    pp::require(pp::ui::detail::store_assets::normalizeAssetKey("  SSM: \tWeapons\\Gun_\xA0.SSM  ") ==
                    "weapons/gun_\xA0.ssm",
                "ascii-ws: store_assets preserves high-bit bytes while normalizing ASCII and prefix");
    pp::require(pp::ui::detail::store_assets::normalizeAssetKey("SSM: \t\v\f ").empty(),
                "ascii-ws: store_assets bare ssm prefix with ASCII whitespace normalizes empty");

    // dinopedia: StatRange8::parse rejects ASCII whitespace-prefixed tokens; find treats 0xA0 as non-blank.
    pp::require(!pp::ui::StatRange8::parse(" 1:2:3:4:5:6:7:8").valid,
                "ascii-ws: StatRange8 rejects leading ASCII space");
    pp::require(!pp::ui::StatRange8::parse("1:2:\t3:4:5:6:7:8").valid,
                "ascii-ws: StatRange8 rejects leading ASCII tab");
    const char* sss = "object Rex\xA0:Carnivore\n{\n  set Desc \"Non-ASCII suffix\"\n}\n";
    const auto cat = pp::ui::DinopediaCatalog::buildFromSss(sss);
    pp::require(cat.find(" \t\r\n\v\f") == nullptr,
                "ascii-ws: dinopedia find rejects ASCII whitespace-only queries");
    pp::require(cat.find("rex\xA0") != nullptr,
                "ascii-ws: dinopedia find matches ASCII case-insensitively with high-bit byte");
}

void testStrictAsciiIntAndCsvWhitespace() {
    // career_flow: parseInt32 handles exact int32 bounds, ASCII whitespace, and rejects overflow/NUL/NBSP.
    pp::require(pp::ui::parseInt32(" \t\r\n\v\f-2147483648 \v\f\r\n") ==
                    std::numeric_limits<std::int32_t>::min(),
                "ascii-int: parseInt32 accepts INT32_MIN with ASCII whitespace");
    pp::require(pp::ui::parseInt32("+2147483647") ==
                    std::numeric_limits<std::int32_t>::max(),
                "ascii-int: parseInt32 accepts +INT32_MAX");
    pp::require(!pp::ui::parseInt32("2147483648").has_value(),
                "ascii-int: parseInt32 rejects INT32_MAX+1");
    pp::require(!pp::ui::parseInt32("-2147483649").has_value(),
                "ascii-int: parseInt32 rejects INT32_MIN-1");
    pp::require(!pp::ui::parseInt32(std::string_view("12\0x", 4)).has_value(),
                "ascii-int: parseInt32 rejects embedded NUL");
    pp::require(!pp::ui::parseInt32("\xA0" "42").has_value(),
                "ascii-int: parseInt32 rejects high-bit NBSP prefix");
    pp::require(!pp::ui::parseInt32("+").has_value() && !pp::ui::parseInt32("-").has_value(),
                "ascii-int: parseInt32 rejects bare sign");
    pp::require(!pp::ui::parseInt32("12px").has_value(),
                "ascii-int: parseInt32 rejects trailing characters");

    // profile_adapter: CSV splitters trim all ASCII whitespace and singleTokenOrDefault replaces \v/\f.
    const auto ordered = pp::profile::detail::splitOrderedCsv(" \vrifle\f,\r\nshotgun\t,\vrifle\n ");
    pp::require(ordered.size() == 2u && ordered[0] == "rifle" && ordered[1] == "shotgun",
                "ascii-int: splitOrderedCsv trims all ASCII whitespace and deduplicates");
    const auto unordered = pp::profile::detail::splitCsv("\v\fbait\r\n, \t\f ,callbox\v");
    pp::require(unordered.size() == 2u && unordered.count("bait") == 1u &&
                    unordered.count("callbox") == 1u,
                "ascii-int: splitCsv trims all ASCII whitespace and skips blank items");
    pp::require(pp::profile::detail::singleTokenOrDefault("T\vRex\fAlpha", "Unknown") ==
                    "T_Rex_Alpha",
                "ascii-int: singleTokenOrDefault replaces vertical tab and form feed");
    pp::ui::TrophyRecord tr;
    tr.species = "T\vRex\fAlpha";
    tr.sex = "m\vale";
    tr.weight = 420;
    const auto obs = pp::profile::toObservedTrophy(tr, 1);
    const std::string serialized = pp::profile::serializeTrophyObserved(obs);
    pp::require(serialized.find("T_Rex_Alpha") != std::string::npos &&
                    serialized.find("m_ale") != std::string::npos,
                "ascii-int: serialized trophy contains sanitized \\v/\\f tokens");

    // dinopedia: parseStrictInt32 rejects embedded NUL, high-bit prefixes, and overflow.
    pp::require(!pp::ui::detail::dinopedia::parseStrictInt32(std::string_view("1\0x", 3)).has_value(),
                "ascii-int: dinopedia parseStrictInt32 rejects embedded NUL");
    pp::require(pp::ui::detail::dinopedia::parseStrictInt32("-2147483648") ==
                    std::numeric_limits<std::int32_t>::min(),
                "ascii-int: dinopedia parseStrictInt32 accepts INT32_MIN");
    pp::require(!pp::ui::detail::dinopedia::parseStrictInt32("2147483648").has_value(),
                "ascii-int: dinopedia parseStrictInt32 rejects overflow");
    pp::require(!pp::ui::StatRange8::parse(std::string_view("1:2:3:4:5:6:7:8\0bad", 19)).valid,
                "ascii-int: StatRange8 rejects embedded NUL");
    const char* herdSss =
        "object BadHerd:Herbivore\n{\n  set herdsize 2:3\xA0\n}\n"
        "object GoodHerd:Herbivore\n{\n  set herdsize 4:9\n}\n";
    const auto herdCat = pp::ui::DinopediaCatalog::buildFromSss(herdSss);
    const auto* bad = herdCat.find("BadHerd");
    const auto* good = herdCat.find("GoodHerd");
    pp::require(bad != nullptr && bad->herdSizeMin == 0 && bad->herdSizeMax == 0,
                "ascii-int: herdsize rejects trailing non-ASCII byte");
    pp::require(good != nullptr && good->herdSizeMin == 4 && good->herdSizeMax == 9,
                "ascii-int: herdsize accepts valid decimal pair");
}

void testTrophyViewUnknownFilterAndSessionBridgeBackfill() {
    // buildTrophyRoomView should match blank/whitespace-only species when filtering by "Unknown".
    pp::ui::TrophyRecord blankTrophy;
    blankTrophy.species = "";
    blankTrophy.sex = "male";
    blankTrophy.weight = 1200;
    blankTrophy.missionName = "   ";
    blankTrophy.mapName = "\t ";

    pp::ui::TrophyRecord wsTrophy;
    wsTrophy.species = "   \t";
    wsTrophy.sex = "female";
    wsTrophy.weight = 800;
    wsTrophy.missionName = "Hunt 2";

    pp::ui::TrophyRecord rexTrophy;
    rexTrophy.species = "TRex";
    rexTrophy.sex = "male";
    rexTrophy.weight = 9000;

    const auto gallery = pp::ui::TrophyRoomGallery::build({blankTrophy, wsTrophy, rexTrophy});
    pp::require(gallery.signs()[0].missionLabel.empty(),
                "trophy-view: whitespace-only missionName and mapName yield empty missionLabel");

    const auto unknownVm = pp::ui::buildTrophyRoomView(
        gallery, pp::ui::TrophySortOrder::WeightDescending, "Unknown");
    pp::require(unknownVm.rows.size() == 2u,
                "trophy-view: Unknown filter matches empty and whitespace-only species");
    pp::require(unknownVm.rows[0].title == "Unknown" && unknownVm.rows[0].value == "1200 lbs",
                "trophy-view: Unknown filter respects WeightDescending sort");
    pp::require(std::find(unknownVm.summaryLines.begin(), unknownVm.summaryLines.end(),
                          "Showing: 2") != unknownVm.summaryLines.end(),
                "trophy-view: summaryReports Showing: 2 for Unknown filter");

    // formatAverageWeightLabel guards non-finite inputs safely.
    pp::require(pp::ui::formatAverageWeightLabel(std::numeric_limits<double>::quiet_NaN()) == "0.0 lbs",
                "trophy-view: formatAverageWeightLabel guards NaN");
    pp::require(pp::ui::formatAverageWeightLabel(std::numeric_limits<double>::infinity()) == "0.0 lbs",
                "trophy-view: formatAverageWeightLabel guards +Inf");
    pp::require(pp::ui::formatAverageWeightLabel(-std::numeric_limits<double>::infinity()) == "0.0 lbs",
                "trophy-view: formatAverageWeightLabel guards -Inf");

    // CareerSessionBridge backfills blank/whitespace-only weaponId from equippedWeaponIds.
    pp::ui::HuntBriefingData briefing;
    briefing.hunterName = "Rex";
    briefing.contractObjectName = "E1M1";
    briefing.mapName = "zone01";
    briefing.equippedWeaponId = "   ";
    briefing.equippedWeaponIds = {"\t", "Rifle", "Pistol"};
    const auto desc = pp::ui::CareerSessionBridge::buildDescriptor(briefing);
    pp::require(desc.weaponId == "Rifle",
                "session-bridge: blank weaponId backfilled from first non-whitespace equippedWeaponIds entry");
    pp::require(desc.isValid(),
                "session-bridge: backfilled descriptor is valid");
}

void testCareerFlowWeaponSlotNormalizationAndGuards() {
    // 1. CareerFlow::selectProfile strips blank/whitespace-only entries and backfills equippedWeaponId.
    pp::ui::HunterProfileState prof;
    prof.name = "Dana";
    prof.ownedWeapons = {"Rifle", "Shotgun"};
    prof.equippedWeaponId = "   ";
    prof.equippedWeaponIds = {"\t", "Rifle", "  "};
    pp::ui::CareerFlow flow;
    pp::require(flow.selectProfile(prof).ok, "career-flow: selectProfile accepts valid hunter");
    pp::require(flow.activeProfile()->equippedWeaponIds.size() == 1u &&
                    flow.activeProfile()->equippedWeaponIds.front() == "Rifle",
                "career-flow: selectProfile strips blank equippedWeaponIds entries");
    pp::require(flow.activeProfile()->equippedWeaponId == "Rifle",
                "career-flow: selectProfile backfills blank equippedWeaponId");

    // 2. CareerFlow::enterHuntBriefing backfills blank equippedWeaponId from equippedWeaponIds.
    pp::ui::CareerCatalog cat;
    pp::ui::ContractEntry contract;
    contract.objectName = "Mission11";
    contract.displayName = "Test Hunt";
    contract.mapName = "zone01";
    cat.contracts.push_back(contract);
    pp::require(flow.selectContract(cat, "Mission11", false).ok,
                "career-flow: selectContract succeeds");
    flow.activeProfile()->equippedWeaponId = "   ";
    flow.activeProfile()->equippedWeaponIds = {"\t", "Shotgun"};
    pp::require(flow.transitionTo(pp::ui::ScreenId::ContractSelect).ok,
                "career-flow: transition to ContractSelect succeeds");
    pp::require(flow.enterHuntBriefing().ok, "career-flow: enterHuntBriefing succeeds");
    pp::require(flow.currentBriefing()->equippedWeaponId == "Shotgun",
                "career-flow: enterHuntBriefing backfills blank equippedWeaponId");

    // 3. formatAverageWeightLabel guards huge finite values against int64 overflow.
    pp::require(pp::ui::formatAverageWeightLabel(1.0e20) == "0.0 lbs",
                "trophy-view: formatAverageWeightLabel guards huge finite value");
    pp::require(pp::ui::formatAverageWeightLabel(123.45) == "123.5 lbs",
                "trophy-view: formatAverageWeightLabel formats normal positive value");

    // 4. StoreAssetReport::find trims leading/trailing ASCII whitespace.
    pp::ui::StoreAssetReport report;
    pp::ui::StoreAssetCheck check;
    check.itemId = "TrankProj";
    report.checks.push_back(check);
    pp::require(report.find("  trankproj\t") != nullptr,
                "store-assets: find trims ASCII whitespace and matches case-insensitively");
    pp::require(report.find("   ") == nullptr,
                "store-assets: find rejects whitespace-only itemId");

    // 5. parseTrophyEntry normalizes blank/whitespace-only sex to "unknown".
    const auto parsed = pp::profile::detail::parseTrophyEntry("Raptor|   |450|zone01|Mission11");
    pp::require(parsed.has_value() && parsed->sex == "unknown",
                "profile-adapter: parseTrophyEntry normalizes blank sex to unknown");
}

void testLookupTrimmingAndFinishHuntTrophySexNormalization() {
    // 1. CareerCatalog lookup methods trim ASCII whitespace and reject blank queries.
    pp::ui::CareerCatalog cat;
    pp::ui::ContractEntry contract;
    contract.objectName = "Mission11";
    contract.displayName = "Test Hunt";
    contract.mapName = "zone01";
    cat.contracts.push_back(contract);
    pp::ui::StoreItem weapon;
    weapon.kind = pp::ui::StoreItem::Kind::Weapon;
    weapon.id = "TrankProj";
    cat.weapons.push_back(weapon);
    pp::ui::StoreItem equip;
    equip.kind = pp::ui::StoreItem::Kind::Equipment;
    equip.id = "Binoculars";
    cat.equipment.push_back(equip);

    pp::require(cat.findContract("  mission11\t") != nullptr,
                "career-catalog: findContract trims ASCII whitespace");
    pp::require(cat.findContract("   ") == nullptr,
                "career-catalog: findContract rejects whitespace-only query");
    pp::require(cat.findWeapon("\ttrankproj ") != nullptr,
                "career-catalog: findWeapon trims ASCII whitespace");
    pp::require(cat.findWeapon(" \t ") == nullptr,
                "career-catalog: findWeapon rejects whitespace-only query");
    pp::require(cat.findEquipment(" binoculars\r\n") != nullptr,
                "career-catalog: findEquipment trims ASCII whitespace");
    pp::require(cat.findEquipment("   ") == nullptr,
                "career-catalog: findEquipment rejects whitespace-only query");

    // 2. CareerFlow::finishHunt normalizes blank/whitespace-only trophy sex to "unknown".
    pp::ui::HunterProfileState prof;
    prof.name = "Alex";
    pp::ui::CareerFlow flow;
    pp::require(flow.selectProfile(prof).ok, "finish-hunt: selectProfile ok");
    pp::require(flow.transitionTo(pp::ui::ScreenId::ContractSelect).ok, "finish-hunt: ContractSelect ok");
    pp::require(flow.selectContract(cat, "Mission11", false).ok, "finish-hunt: selectContract ok");
    pp::require(flow.enterHuntBriefing().ok, "finish-hunt: enterHuntBriefing ok");
    pp::require(flow.transitionTo(pp::ui::ScreenId::Loading).ok, "finish-hunt: Loading ok");
    pp::require(flow.transitionTo(pp::ui::ScreenId::InHunt).ok, "finish-hunt: InHunt ok");
    pp::ui::PostHuntOutcome outcome;
    outcome.succeeded = true;
    outcome.missionObjectName = "Mission11";
    outcome.trophy = pp::ui::TrophyRecord{"TRex", "   \t", 5000, "zone01", "Mission11"};
    pp::require(flow.finishHunt(outcome).ok, "finish-hunt: finishHunt ok");
    pp::require(flow.activeProfile()->trophies.size() == 1u &&
                    flow.activeProfile()->trophies.front().sex == "unknown",
                "finish-hunt: normalizes blank trophy sex to unknown");

    // 3. TrophyRoomGallery lookup/filter methods trim leading/trailing ASCII whitespace.
    const auto gallery = pp::ui::TrophyRoomGallery::build({
        {"TRex", "male", 5000, "zone01", "Mission11"},
        {"Raptor", "female", 600, "zone02", "Mission12"},
    });
    pp::require(gallery.findByActor("  trophy-trex-0\t") != nullptr,
                "trophy-gallery: findByActor trims ASCII whitespace");
    pp::require(gallery.weightStatsForSpecies("  trex  ").count == 1u,
                "trophy-gallery: weightStatsForSpecies trims ASCII whitespace");
    pp::require(gallery.weightStatsForZone(" zone02\t").count == 1u,
                "trophy-gallery: weightStatsForZone trims ASCII whitespace");
    pp::require(gallery.weightStatsForMission("\tmission11 ").count == 1u,
                "trophy-gallery: weightStatsForMission trims ASCII whitespace");
    pp::require(gallery.weightStatsForSex("  MALE ").count == 1u,
                "trophy-gallery: weightStatsForSex trims ASCII whitespace");
    pp::require(gallery.signsForZone(" zone01 ").size() == 1u,
                "trophy-gallery: signsForZone trims ASCII whitespace");
    pp::require(gallery.signsForMission(" mission12 ").size() == 1u,
                "trophy-gallery: signsForMission trims ASCII whitespace");
    pp::require(gallery.signsForSpecies(" raptor ").size() == 1u,
                "trophy-gallery: signsForSpecies trims ASCII whitespace");
    pp::require(gallery.heaviestForSpecies("  trex ") != nullptr,
                "trophy-gallery: heaviestForSpecies trims ASCII whitespace");
    pp::require(gallery.lightestForSpecies("  raptor\t") != nullptr,
                "trophy-gallery: lightestForSpecies trims ASCII whitespace");
    pp::require(gallery.filter("  trex ", "  male ", 4000).size() == 1u,
                "trophy-gallery: filter trims ASCII whitespace");
    const auto speciesBuckets = gallery.speciesSummaries();
    pp::require(pp::ui::TrophyRoomGallery::findBucketByKey(speciesBuckets, "  trex\t") != nullptr,
                "trophy-gallery: findBucketByKey trims ASCII whitespace");

    // 4. DinopediaCatalog::find trims leading/trailing ASCII whitespace.
    const auto dinoCat = pp::ui::DinopediaCatalog::buildFromSss(
        "object TestRaptor:Carnivore\n{\n"
        "  set desc Swift\n"
        "}\n");
    pp::require(dinoCat.find("  testraptor\t") != nullptr,
                "dinopedia: find trims ASCII whitespace");
    pp::require(dinoCat.find("   ") == nullptr,
                "dinopedia: find rejects whitespace-only query");
}

void testSessionBridgeBlankVectorBackfillAndSingleTokenTrim() {
    // 1. CareerSessionBridge::buildDescriptor drops blank weapon ids and backfills weaponId.
    pp::ui::HuntBriefingData briefing;
    briefing.hunterName = "Alex";
    briefing.contractObjectName = "Mission11";
    briefing.mapName = "zone01";
    briefing.equippedWeaponId = "rifle_1";
    briefing.equippedWeaponIds = {"   ", "\t", ""};
    const auto desc1 = pp::ui::CareerSessionBridge::buildDescriptor(briefing);
    pp::require(desc1.equippedWeaponIds.size() == 1u &&
                    desc1.equippedWeaponIds.front() == "rifle_1" &&
                    desc1.weaponId == "rifle_1",
                "session-bridge: blank-only equippedWeaponIds backfills weaponId");

    // 2. Mixed blank + valid entries keep only trimmed valid entries and backfill missing weaponId.
    briefing.equippedWeaponId = "   ";
    briefing.equippedWeaponIds = {"", " shotgun_2 ", "  ", "trank_3"};
    const auto desc2 = pp::ui::CareerSessionBridge::buildDescriptor(briefing);
    pp::require(desc2.equippedWeaponIds.size() == 2u &&
                    desc2.equippedWeaponIds[0] == "shotgun_2" &&
                    desc2.equippedWeaponIds[1] == "trank_3" &&
                    desc2.weaponId == "shotgun_2",
                "session-bridge: filters blank entries, trims, and backfills weaponId");

    // 3. singleTokenOrDefault trims leading/trailing ASCII whitespace before replacing inner spaces.
    pp::require(pp::profile::detail::singleTokenOrDefault("  T Rex \t", "Unknown") == "T_Rex",
                "profile-adapter: singleTokenOrDefault trims outer ASCII whitespace");
    pp::require(pp::profile::detail::singleTokenOrDefault(" \t\r\n ", "Unknown") == "Unknown",
                "profile-adapter: singleTokenOrDefault returns fallback for blank input");
    const auto obs = pp::profile::toObservedTrophy(
        pp::ui::TrophyRecord{"  T Rex  ", " male\t", 4200, "zone01", "Mission11"}, 1);
    pp::require(obs.firstWord == "T_Rex" && obs.secondWord == "male",
                "profile-adapter: toObservedTrophy uses trimmed single tokens");
}

void testTrophyRoomAndAdapterAsciiTrimming() {
    using namespace pp::ui;
    using namespace pp::profile;

    // 1. TrophyRoomGallery trims outer ASCII whitespace across keys, labels, actor names, and queries.
    const std::vector<TrophyRecord> trophies = {
        TrophyRecord{"  T-Rex \t", "  Male\r", 4800, "  zone01 ", "  Mission11\t"},
        TrophyRecord{"   ", " \t ", 1200, "\r\n", "   "},
    };
    const auto gallery = TrophyRoomGallery::build(trophies);
    pp::require(gallery.totalCount() == 2u, "trophy-trim: totalCount matches");

    const auto* rex = gallery.findBySlot(0);
    pp::require(rex != nullptr &&
                    rex->signAssetKey == "ssm:trophy_sign_t-rex" &&
                    rex->actorName == "Trophy-T-Rex-0" &&
                    rex->sexLabel == "Male" &&
                    rex->missionLabel == "Mission11",
                "trophy-trim: sign fields trim outer ASCII whitespace");
    pp::require(gallery.findByActor("Trophy-T-Rex-0") == rex,
                "trophy-trim: findByActor matches trimmed actor name");
    pp::require(gallery.signsForSpecies("T-Rex").size() == 1u &&
                    gallery.signsForZone("zone01").size() == 1u &&
                    gallery.signsForMission("Mission11").size() == 1u &&
                    gallery.filter("t-rex", "male", 4000).size() == 1u,
                "trophy-trim: species/zone/mission/sex queries match trimmed values");
    pp::require(gallery.weightStatsForSpecies("T-Rex").count == 1u &&
                    gallery.weightStatsForZone("zone01").count == 1u &&
                    gallery.weightStatsForMission("Mission11").count == 1u &&
                    gallery.weightStatsForSex("male").count == 1u,
                "trophy-trim: weight stats match trimmed values");
    const auto card = gallery.buildInfoCard(0);
    pp::require(card.has_value() && card->species == "T-Rex" &&
                    card->title == "T-Rex (Personal Best)",
                "trophy-trim: info card trims species");
    const auto buckets = gallery.speciesSummaries();
    const auto* rexBucket = TrophyRoomGallery::findBucketByKey(buckets, "t-rex");
    pp::require(rexBucket != nullptr && rexBucket->label == "T-Rex",
                "trophy-trim: bucket summary trims key and label");
    const std::string line = TrophyRoomGallery::formatBucketLine(
        rexBucket->label, rexBucket->stats, rexBucket->heaviest);
    pp::require(line.find("Best: T-Rex 4800 lbs") != std::string::npos,
                "trophy-trim: formatBucketLine trims heaviest species");

    // 2. profile_adapter CSV helpers trim ASCII whitespace on join and split.
    const std::set<std::string> setItems = {"  rifle ", "\t", " pistol\r"};
    pp::require(pp::profile::detail::joinCsv(setItems) == "rifle,pistol",
                "adapter-trim: joinCsv trims and skips blanks");
    const std::vector<std::string> vecItems = {"  shotgun_1 ", "   ", "\trifle_2\n"};
    pp::require(pp::profile::detail::joinOrderedCsv(vecItems) == "shotgun_1,rifle_2",
                "adapter-trim: joinOrderedCsv trims and skips blanks");
    const auto splitVec = pp::profile::detail::splitOrderedCsv("  a , \t , b , a ");
    pp::require(splitVec.size() == 2u && splitVec[0] == "a" && splitVec[1] == "b",
                "adapter-trim: splitOrderedCsv trims and deduplicates");

    // 3. serializeTrophyEntry and parseTrophyEntry trim outer ASCII whitespace.
    const TrophyRecord rawTrophy{"  Raptor \t", " female ", 950, " zone02 ", " Mission05 "};
    const std::string serialized = pp::profile::detail::serializeTrophyEntry(rawTrophy);
    pp::require(serialized == "Raptor|female|950|zone02|Mission05",
                "adapter-trim: serializeTrophyEntry trims fields");
    const auto parsed = pp::profile::detail::parseTrophyEntry("  Raptor |  | 950 | zone02 | Mission05  ");
    pp::require(parsed.has_value() &&
                    parsed->species == "Raptor" &&
                    parsed->sex == "unknown" &&
                    parsed->weight == 950 &&
                    parsed->mapName == "zone02" &&
                    parsed->missionName == "Mission05",
                "adapter-trim: parseTrophyEntry trims fields and defaults blank sex");
}

void testSessionBridgeCareerFlowStoreAndDinopediaTrimming() {
    using pp::ui::CareerCatalog;
    using pp::ui::CareerFlow;
    using pp::ui::CareerSessionBridge;
    using pp::ui::ContractEntry;
    using pp::ui::HuntBriefingData;
    using pp::ui::HunterProfileState;
    using pp::ui::PostHuntOutcome;
    using pp::ui::ScreenId;
    using pp::ui::StatRange8;
    using pp::ui::StoreAssetCheck;
    using pp::ui::StoreAssetReport;
    using pp::ui::StoreItem;
    using pp::ui::TrophyRecord;

    // 1. CareerSessionBridge trims all briefing/contract strings and skips blank equipment IDs.
    HuntBriefingData briefing;
    briefing.hunterName = "  Alex \t";
    briefing.contractObjectName = "   ";
    briefing.contractDisplayName = "\t  ";
    briefing.mapName = "  ";
    briefing.timeOfDay = "  ";
    briefing.equippedWeaponId = "  ";
    briefing.equippedWeaponIds = {"  ", " \tRifle ", "Pistol "};
    briefing.equippedEquipmentIds = {"   ", " CoverScent\t", "\n"};
    pp::ui::ContractEntry contract;
    contract.objectName = " Mission11 ";
    contract.displayName = " First Hunt ";
    contract.mapName = " zone01 ";
    contract.timeOfDay = " 06:30 ";
    const auto desc = CareerSessionBridge::buildDescriptor(briefing, &contract);
    pp::require(desc.isValid() &&
                    desc.hunterName == "Alex" &&
                    desc.contractObjectName == "Mission11" &&
                    desc.contractDisplayName == "First Hunt" &&
                    desc.zoneName == "zone01" &&
                    desc.timeOfDay == "06:30" &&
                    desc.weaponId == "Rifle" &&
                    desc.equippedWeaponIds.size() == 2u &&
                    desc.equippedWeaponIds[0] == "Rifle" &&
                    desc.equippedWeaponIds[1] == "Pistol" &&
                    desc.equippedEquipmentIds.size() == 1u &&
                    desc.equippedEquipmentIds[0] == "CoverScent",
                "bridge-trim: descriptor trims fields and filters blank equipment");

    // 2. StoreAssetReport::find trims both stored itemId and query.
    StoreAssetReport report;
    StoreAssetCheck check;
    check.itemId = "  Rifle  ";
    report.checks.push_back(check);
    pp::require(report.find(" \tRIFLE ") != nullptr,
                "store-trim: StoreAssetReport::find trims stored and query itemId");

    // 3. CareerCatalog lookups trim stored IDs.
    CareerCatalog cat;
    cat.contracts.push_back(contract);
    StoreItem weapon;
    weapon.kind = StoreItem::Kind::Weapon;
    weapon.id = " Rifle ";
    cat.weapons.push_back(weapon);
    StoreItem eq;
    eq.kind = StoreItem::Kind::Equipment;
    eq.id = " CoverScent ";
    cat.equipment.push_back(eq);
    pp::require(cat.findContract(" mission11 ") != nullptr &&
                    cat.findWeapon(" rifle ") != nullptr &&
                    cat.findEquipment(" coverscent ") != nullptr,
                "catalog-trim: lookups trim stored ids");

    // 4. CareerFlow weapon/equipment/briefing/finishHunt trim ASCII whitespace.
    HunterProfileState profile;
    profile.name = "Alex";
    profile.ownedWeapons.insert("Rifle");
    profile.ownedWeapons.insert("Pistol");
    profile.ownedEquipment.insert("CoverScent");
    profile.equippedWeaponId = "  Rifle ";
    CareerFlow flow;
    pp::require(flow.selectProfile(profile).ok, "career-trim: selectProfile");
    pp::require(flow.activeProfile()->isWeaponEquipped("  Rifle\t"),
                "career-trim: isWeaponEquipped trims both sides");
    pp::require(flow.equipWeaponSlot(" Pistol ", true).ok,
                "career-trim: equipWeaponSlot trims id");
    pp::require(flow.equipWeapon(" Pistol ").ok,
                "career-trim: equipWeapon trims id");
    pp::require(flow.activeProfile()->equippedWeaponId == "Pistol" &&
                    flow.activeProfile()->equippedWeaponIds.size() == 2u &&
                    flow.activeProfile()->equippedWeaponIds[0] == "Pistol" &&
                    flow.activeProfile()->equippedWeaponIds[1] == "Rifle",
                "career-trim: equipped weapon ids are canonical");
    pp::require(flow.equipEquipment(" CoverScent ", true).ok &&
                    flow.activeProfile()->equippedEquipmentIds.count("CoverScent") == 1u,
                "career-trim: equipEquipment trims id");
    pp::require(flow.selectContract(cat, "Mission11").ok, "career-trim: selectContract");
    pp::require(flow.transitionTo(ScreenId::ContractSelect).ok, "career-trim: enter ContractSelect");
    pp::require(flow.enterHuntBriefing().ok, "career-trim: enterHuntBriefing");
    pp::require(flow.currentBriefing()->equippedWeaponId == "Pistol" &&
                    flow.currentBriefing()->equippedEquipmentIds.size() == 1u &&
                    flow.currentBriefing()->equippedEquipmentIds[0] == "CoverScent",
                "career-trim: briefing loadout trimmed");
    pp::require(flow.transitionTo(ScreenId::Loading).ok &&
                    flow.transitionTo(ScreenId::InHunt).ok,
                "career-trim: enter InHunt");
    PostHuntOutcome outcome;
    outcome.succeeded = true;
    outcome.missionObjectName = "  Mission11 \t";
    outcome.trophy = TrophyRecord{"  TRex  ", "  ", 4200, "  zone01 ", "  Mission11 "};
    pp::require(flow.finishHunt(outcome).ok, "career-trim: finishHunt");
    pp::require(flow.activeProfile()->completedMissions.count("Mission11") == 1u,
                "career-trim: completedMissions trimmed");
    pp::require(flow.activeProfile()->trophies.size() == 1u &&
                    flow.activeProfile()->trophies[0].species == "TRex" &&
                    flow.activeProfile()->trophies[0].sex == "unknown" &&
                    flow.activeProfile()->trophies[0].mapName == "zone01" &&
                    flow.activeProfile()->trophies[0].missionName == "Mission11",
                "career-trim: finishHunt trophy fields trimmed");

    // 5. StatRange8::parse remains strict and rejects ASCII whitespace.
    const StatRange8 range = StatRange8::parse(" 1 : 2 : 3 : 4 : 5 : 6 : 7 : 8 \t");
    pp::require(!range.valid,
                "dinopedia-trim: StatRange8::parse stays strict on whitespace");
}

static void testScreenModelsAndControllerAsciiTrimming() {
    using namespace pp::ui;

    // 1. loaderBackgroundAssetKey trims CR/LF/VT/FF/tab/space.
    pp::require(loaderBackgroundAssetKey(" \r\n night \t\v ", false) == "loader:load_night",
                "screen-trim: loaderBackgroundAssetKey trims full ASCII whitespace");
    pp::require(loaderBackgroundAssetKey(" \f 06:30 \r\n ", false) == "loader:load_dawn",
                "screen-trim: loaderBackgroundAssetKey trims HH:MM");

    // 2. dinopediaPreviewAssetKey trims ASCII whitespace before lowercasing.
    pp::require(dinopediaPreviewAssetKey(" \t Velociraptor \r\n ") ==
                    "dino_pedia_previews:velociraptor",
                "screen-trim: dinopediaPreviewAssetKey trims species id");

    // 3. findControlCommand / findControlLabel trim ASCII whitespace.
    pp::require(findControlCommand("  Reload Weapon  ") == kControlReloadCmd,
                "screen-trim: findControlCommand trims label");
    pp::require(findControlLabel("\t" + std::string(kControlReloadCmd) + "\r\n") ==
                    kControlReloadWeaponLabel,
                "screen-trim: findControlLabel trims command");

    // 4. buildProfileSelectView trims activeName and lastHunter and matches trimmed names.
    const ScreenViewModel profVm = buildProfileSelectView({"Alex", "Casey"}, "  Alex \t", "\r\n Casey ");
    pp::require(profVm.summaryLines.size() >= 1 && profVm.summaryLines[0] == "Last hunter: Casey",
                "screen-trim: buildProfileSelectView trims lastHunter summary");
    const ScreenRow* alexRow = profVm.findRow("Alex");
    const ScreenRow* caseyRow = profVm.findRow("Casey");
    pp::require(alexRow != nullptr && alexRow->selected && alexRow->badge == "Active",
                "screen-trim: buildProfileSelectView matches trimmed activeName");
    pp::require(caseyRow != nullptr && caseyRow->badge == "Last",
                "screen-trim: buildProfileSelectView matches trimmed lastHunter");

    // 5. buildSettingsView trims lastHunter and lastMission.
    SettingsSnapshot settings;
    settings.lastHunter = "  Alex \t";
    settings.lastMission = "\r\n Mission11  ";
    const ScreenViewModel settingsVm = buildSettingsView(settings);
    pp::require(settingsVm.summaryLines.size() >= 2 &&
                    settingsVm.summaryLines[0] == "Last hunter: Alex" &&
                    settingsVm.summaryLines[1] == "Last mission: Mission11",
                "screen-trim: buildSettingsView trims lastHunter/lastMission");

    // 6. buildContractSelectView & buildTrophyRoomView trim fields and filters.
    CareerCatalog cat;
    ContractEntry c;
    c.objectName = "  Mission11  ";
    c.displayName = " \t First Hunt \r\n ";
    c.mapName = "  zone01  ";
    c.requiredBaseEpisode = 1;
    c.requiredSubEpisode = 1;
    cat.contracts.push_back(c);

    CareerFlow flow;
    HunterProfileState p;
    p.name = "Alex";
    p.credits = 500;
    p.ownedWeapons.insert("Rifle");
    p.equippedWeaponId = "  Rifle  ";
    p.equippedWeaponIds = {"  Rifle  "};
    p.trophies.push_back({"  TRex \t", "  Male  ", 4200, "zone01", "  Mission11  "});
    pp::require(flow.selectProfile(p).ok, "screen-trim: selectProfile");

    const ScreenViewModel contractVm = buildContractSelectView(flow, cat, false);
    pp::require(contractVm.rows.size() == 1 &&
                    contractVm.rows[0].title == "First Hunt" &&
                    contractVm.rows[0].subtitle == "zone01",
                "screen-trim: buildContractSelectView trims title/subtitle");

    const TrophyRoomGallery gallery = TrophyRoomGallery::build(flow.activeProfile()->trophies);
    const ScreenViewModel trophyVm = buildTrophyRoomView(gallery, TrophySortOrder::SlotIndex, " \t trex \r\n ");
    pp::require(trophyVm.rows.size() == 1 &&
                    trophyVm.rows[0].title == "TRex" &&
                    trophyVm.rows[0].subtitle == "Male - Mission11",
                "screen-trim: buildTrophyRoomView trims filter/species/mission");
    bool foundFilterLine = false;
    for (const auto& line : trophyVm.summaryLines) {
        if (line == "Filter: trex") foundFilterLine = true;
    }
    pp::require(foundFilterLine, "screen-trim: buildTrophyRoomView trims Filter summary line");

    // 7. MenuController::setTrophySpeciesFilter trims ASCII whitespace.
    const auto tmpDir = std::filesystem::temp_directory_path() / "pp_ms_trim_ctrl_test";
    std::error_code ec;
    std::filesystem::remove_all(tmpDir, ec);
    std::filesystem::create_directories(tmpDir, ec);
    const auto root = pp::profile::SandboxRoot::fromPath(tmpDir);
    const pp::profile::SandboxProfileStore store(root);
    MenuController ctrl(store, cat);
    ctrl.setTrophySpeciesFilter(" \t TRex \r\n ");
    pp::require(ctrl.trophySpeciesFilter() == "TRex",
                "screen-trim: MenuController::setTrophySpeciesFilter trims input");
    std::filesystem::remove_all(tmpDir, ec);
}

void testGameConfigAndDispatchActionAsciiTrimming() {
    using namespace pp::profile;
    using namespace pp::ui;

    // 1. GameConfig trims leading/trailing ASCII whitespace on last_hunter / last_mission
    //    while preserving internal spaces and normalizing whitespace-only values to empty.
    GameConfig cfg;
    cfg.setLastHunter(" \t Big Bob \r\v\f ");
    pp::require(cfg.lastHunter() == "Big Bob",
                "cfg-trim: setLastHunter trims outer ASCII whitespace and preserves inner space");
    cfg.setLastHunter(" \t\r\n\v\f ");
    pp::require(cfg.lastHunter().empty(),
                "cfg-trim: setLastHunter normalizes whitespace-only value to empty");
    upsertSetRecord(cfg.script, "last_hunter", "  ReadTrim  ", true);
    pp::require(cfg.lastHunter() == "ReadTrim",
                "cfg-trim: lastHunter trims raw script value on read");

    cfg.setLastMission(" \t Mission11 \r\v\f ");
    pp::require(cfg.lastMission() == "Mission11",
                "cfg-trim: setLastMission trims outer ASCII whitespace");
    cfg.setLastMission(" \t\r\n\v\f ");
    pp::require(cfg.lastMission().empty(),
                "cfg-trim: setLastMission normalizes whitespace-only value to empty");
    upsertSetRecord(cfg.script, "last_mission", "  M12  ", true);
    pp::require(cfg.lastMission() == "M12",
                "cfg-trim: lastMission trims raw script value on read");

    // 2. MenuController::dispatchAction trims payload for TrophyRoom filter_species /
    //    inspect_trophy and Dinopedia inspect_species.
    ScopedTempDir tmp("dispatch_trim_synth");
    const auto root = SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    CareerCatalog cat;
    const DinopediaCatalog dinoCat = DinopediaCatalog::buildFromSss(
        "object TRex:Carnivore\n"
        "{\n"
        "  set desc \"Tyrant lizard\"\n"
        "}\n");

    MenuController ctrl(store, cat, &dinoCat);
    HunterProfileState p;
    p.name = "TrimHunter";
    p.trophies.push_back({"TRex", "male", 5100, "zone01", "M11"});
    pp::require(ctrl.flow().selectProfile(p).ok, "dispatch-trim: selectProfile");

    pp::require(ctrl.flow().transitionTo(ScreenId::TrophyRoom).ok,
                "dispatch-trim: enter TrophyRoom");
    const auto filterRes = ctrl.dispatchAction("filter_species", " \t TRex \r\n ");
    pp::require(filterRes.ok && ctrl.trophySpeciesFilter() == "TRex" &&
                    ctrl.lastStatusMessage() == "Filtered trophies to TRex",
                "dispatch-trim: filter_species trims payload");

    const auto inspectOk = ctrl.dispatchAction("inspect_trophy", " \t Trophy-TRex-0 \r\n ");
    pp::require(inspectOk.ok, "dispatch-trim: inspect_trophy finds trimmed actor");

    const auto inspectMiss = ctrl.dispatchAction("inspect_trophy", " \t Trophy-999 \r\n ");
    pp::require(!inspectMiss.ok &&
                    inspectMiss.error == "trophy actor not found: Trophy-999",
                "dispatch-trim: inspect_trophy trims unmatched actor in error");

    pp::require(ctrl.flow().transitionTo(ScreenId::MainMenu).ok &&
                    ctrl.flow().transitionTo(ScreenId::Dinopedia).ok,
                "dispatch-trim: enter Dinopedia");
    const auto dinoOk = ctrl.dispatchAction("inspect_species", " \t TRex \r\n ");
    pp::require(dinoOk.ok && ctrl.lastStatusMessage() == "Inspected species: TRex",
                "dispatch-trim: inspect_species finds trimmed species");

    const auto dinoMiss = ctrl.dispatchAction("inspect_species", " \t NoSuchDino \r\n ");
    pp::require(!dinoMiss.ok &&
                    dinoMiss.error == "species not found: NoSuchDino",
                "dispatch-trim: inspect_species trims unmatched species in error");
}

void testProfileAdapterAndMainMenuDispatchAsciiTrimming() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("adapter_mainmenu_trim_synth");
    const auto root = SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);

    // 1. saveProfileState trims equippedWeaponId; loadProfileState trims hunter_name
    //    and equipped_weapon (and falls back cleanly on whitespace-only values).
    HunterProfileState p;
    p.name = "TrimSave";
    p.equippedWeaponId = " \t RifleA \r\v\f ";
    p.equippedWeaponIds = {"RifleA"};
    saveProfileState(store, p, true);

    const auto rawPrefs = store.loadDinoPrefs("TrimSave");
    pp::require(rawPrefs.has_value(), "adapter-trim: DinoPrefs exists");
    pp::require(getLastSetValue(*rawPrefs, "equipped_weapon") == std::optional<std::string>("RifleA"),
                "adapter-trim: saveProfileState trims equipped_weapon");

    pp::SaveScript dirtyPrefs = *rawPrefs;
    upsertSetRecord(dirtyPrefs, "hunter_name", " \t SavedBob \t ", true);
    upsertSetRecord(dirtyPrefs, "equipped_weapon", " \t ShotgunB \t ", true);
    upsertSetRecord(dirtyPrefs, "equipped_weapons", "", true);
    store.saveDinoPrefs("TrimSave", dirtyPrefs);

    const auto loaded = loadProfileState(store, "TrimSave");
    pp::require(loaded.has_value() && loaded->name == "SavedBob" &&
                    loaded->equippedWeaponId == "ShotgunB" &&
                    loaded->equippedWeaponIds == std::vector<std::string>{"ShotgunB"},
                "adapter-trim: loadProfileState trims hunter_name and equipped_weapon");

    // 2. MainMenu dispatchAction trims ASCII whitespace around =, ->, and | delimiters.
    CareerCatalog cat;
    MenuController ctrl(store, cat);

    pp::require(ctrl.dispatchAction("set_setting", " \t cl_fov = 85").ok,
                "mm-trim: set_setting trims key");
    pp::require(getLastSetValue(store.loadConfig().script, "cl_fov") ==
                    std::optional<std::string>(" 85"),
                "mm-trim: set_setting preserves value while trimming key");

    pp::require(ctrl.dispatchAction("set_setting_int", " \t cl_fov = 90 \t ").ok,
                "mm-trim: set_setting_int trims key and int value");
    pp::require(store.loadConfig().fov() == std::optional<std::int32_t>(90),
                "mm-trim: set_setting_int persists parsed int");

    pp::require(ctrl.dispatchAction("copy_setting", " \t cl_fov -> \t cl_fov_copy \t ").ok,
                "mm-trim: copy_setting trims src and dst keys");
    pp::require(getLastSetValue(store.loadConfig().script, "cl_fov_copy") ==
                    std::optional<std::string>("90"),
                "mm-trim: copy_setting copies to trimmed dst key");

    pp::require(ctrl.dispatchAction("rename_setting", " \t cl_fov_copy = \t cl_fov_alt \t ").ok,
                "mm-trim: rename_setting trims old and new keys");
    pp::require(!getLastSetValue(store.loadConfig().script, "cl_fov_copy").has_value() &&
                    getLastSetValue(store.loadConfig().script, "cl_fov_alt") ==
                        std::optional<std::string>("90"),
                "mm-trim: rename_setting moves value to trimmed new key");

    pp::require(ctrl.dispatchAction("set_setting", " \t swap_other = 123").ok,
                "mm-trim: seed swap_other");
    pp::require(ctrl.dispatchAction("swap_settings", " \t cl_fov_alt = \t swap_other \t ").ok,
                "mm-trim: swap_settings trims both keys");
    pp::require(getLastSetValue(store.loadConfig().script, "cl_fov_alt") ==
                    std::optional<std::string>(" 123") &&
                    getLastSetValue(store.loadConfig().script, "swap_other") ==
                        std::optional<std::string>("90"),
                "mm-trim: swap_settings swaps trimmed keys");

    pp::require(ctrl.dispatchAction("set_bind", " \t w = \t +forward \t | \t +sprint \t ").ok,
                "mm-trim: set_bind trims key, primary, and secondary");
    const auto cfgAfterBind = store.loadConfig();
    const auto bindIt = std::find_if(
        cfgAfterBind.script.entries.begin(), cfgAfterBind.script.entries.end(),
        [](const pp::ScriptEntry& e) {
            return e.kind == pp::ScriptKind::bind && !e.args.empty() && e.args[0].text == "w";
        });
    pp::require(bindIt != cfgAfterBind.script.entries.end() &&
                    bindIt->args.size() == 3u &&
                    bindIt->args[1].text == "+forward" &&
                    bindIt->args[2].text == "+sprint",
                "mm-trim: set_bind stores trimmed key and commands");

    pp::ui::ScreenFlowTrace resetTrace;
    ctrl.setFlowTrace(&resetTrace);
    pp::require(ctrl.dispatchAction("reset_settings", " \t keep_refs \t ").ok,
                "mm-trim: reset_settings accepts trimmed keep_refs");
    const auto badReset = ctrl.dispatchAction("reset_settings", " \t bogus \t ");
    pp::require(!badReset.ok && badReset.error == "unknown reset_settings mode: bogus" &&
                    resetTrace.entries().back().payload == "bogus",
                "mm-trim: reset_settings trims unknown mode in error and trace");
    const auto badMergeMode = ctrl.dispatchAction("merge_config_backup", " \t snap \t | \t weird \t ");
    pp::require(!badMergeMode.ok && badMergeMode.error == "unknown merge_config_backup mode: weird" &&
                    resetTrace.entries().back().payload == "weird",
                "mm-trim: merge_config_backup trims unknown mode in error and trace");
    const auto emptyMergeName = ctrl.dispatchAction("merge_config_backup", " \t | \t keep \t ");
    pp::require(!emptyMergeName.ok && emptyMergeName.error == "backup name must not be empty" &&
                    resetTrace.entries().back().payload.empty(),
                "mm-trim: merge_config_backup traces empty trimmed name");

    // Empty/whitespace-only keys, targets, modes, and hunter names trace canonical "".
    const auto expectEmptyTrace = [&](const pp::ui::TransitionResult& res, const char* label) {
        pp::require(!res.ok && resetTrace.entries().back().payload.empty(), label);
    };
    expectEmptyTrace(ctrl.setSetting(" \t ", "1"), "mm-trim: setSetting empty key trace");
    expectEmptyTrace(ctrl.removeSetting(" \t "), "mm-trim: removeSetting empty key trace");
    expectEmptyTrace(ctrl.toggleSettingBool(" \t "), "mm-trim: toggleSettingBool empty key trace");
    expectEmptyTrace(ctrl.resetSingleSetting(" \t "), "mm-trim: resetSingleSetting empty key trace");
    expectEmptyTrace(ctrl.setControlBind(" \t ", "+attack"), "mm-trim: setControlBind empty key trace");
    expectEmptyTrace(ctrl.removeControlBind(" \t "), "mm-trim: removeControlBind empty key trace");
    expectEmptyTrace(ctrl.clearSecondaryControlBind(" \t "),
                     "mm-trim: clearSecondaryControlBind empty key trace");
    expectEmptyTrace(ctrl.setSecondaryControlBind(" \t ", "+alt"),
                     "mm-trim: setSecondaryControlBind empty key trace");
    expectEmptyTrace(ctrl.promoteSecondaryControlBind(" \t "),
                     "mm-trim: promoteSecondaryControlBind empty key trace");
    expectEmptyTrace(ctrl.setLayoutDirective("s", " \t ", "screens.scr:main"),
                     "mm-trim: setLayoutDirective empty target trace");
    expectEmptyTrace(ctrl.removeLayoutDirective(" \t "),
                     "mm-trim: removeLayoutDirective empty target trace");
    expectEmptyTrace(ctrl.setLayoutMode(" \t ", "h"),
                     "mm-trim: setLayoutMode empty target trace");
    expectEmptyTrace(ctrl.setLayoutScreenRef(" \t ", "screens.scr:main"),
                     "mm-trim: setLayoutScreenRef empty target trace");
    expectEmptyTrace(ctrl.replaceLayoutMode(" \t ", "h"),
                     "mm-trim: replaceLayoutMode empty oldMode trace");
    expectEmptyTrace(ctrl.replaceLayoutMode("s", " \t "),
                     "mm-trim: replaceLayoutMode empty newMode trace");
    expectEmptyTrace(ctrl.toggleLayoutMode(" \t "),
                     "mm-trim: toggleLayoutMode empty target trace");
    expectEmptyTrace(ctrl.restoreAuthenticLayout(" \t "),
                     "mm-trim: restoreAuthenticLayout empty target trace");
    expectEmptyTrace(ctrl.removeLayoutsForMode(" \t "),
                     "mm-trim: removeLayoutsForMode empty mode trace");
    expectEmptyTrace(ctrl.createHunter(" \t "), "mm-trim: createHunter empty name trace");
    expectEmptyTrace(ctrl.selectHunter(" \t "), "mm-trim: selectHunter empty name trace");
    expectEmptyTrace(ctrl.requestDeleteHunter(" \t "),
                     "mm-trim: requestDeleteHunter empty name trace");
    expectEmptyTrace(ctrl.copyHunter(" \t ", "Dst"), "mm-trim: copyHunter empty src trace");
    expectEmptyTrace(ctrl.copyHunter("Src", " \t "), "mm-trim: copyHunter empty dst trace");
    expectEmptyTrace(ctrl.renameHunter(" \t ", "Dst"), "mm-trim: renameHunter empty old trace");
    expectEmptyTrace(ctrl.renameHunter("Src", " \t "), "mm-trim: renameHunter empty new trace");
    expectEmptyTrace(ctrl.backupActiveHunter(" \t "),
                     "mm-trim: backupActiveHunter empty snapshot trace");
    expectEmptyTrace(ctrl.restoreActiveHunterBackup(" \t "),
                     "mm-trim: restoreActiveHunterBackup empty snapshot trace");
    expectEmptyTrace(ctrl.copyActiveHunter(" \t "),
                     "mm-trim: copyActiveHunter empty dest trace");
    expectEmptyTrace(ctrl.renameActiveHunter(" \t "),
                     "mm-trim: renameActiveHunter empty new name trace");
    expectEmptyTrace(ctrl.unbindControlCommand(" \t "),
                     "mm-trim: unbindControlCommand empty cmd trace");
    expectEmptyTrace(ctrl.copyLayoutDirective(" \t ", "dst"),
                     "mm-trim: copyLayoutDirective empty src trace");
    expectEmptyTrace(ctrl.copyLayoutDirective("src", " \t "),
                     "mm-trim: copyLayoutDirective empty dst trace");
    expectEmptyTrace(ctrl.remapLayoutTarget(" \t ", "dst"),
                     "mm-trim: remapLayoutTarget empty old trace");
    expectEmptyTrace(ctrl.remapLayoutTarget("src", " \t "),
                     "mm-trim: remapLayoutTarget empty new trace");
    expectEmptyTrace(ctrl.swapLayoutTargets(" \t ", "b"),
                     "mm-trim: swapLayoutTargets empty targetA trace");
    expectEmptyTrace(ctrl.swapLayoutTargets("a", " \t "),
                     "mm-trim: swapLayoutTargets empty targetB trace");
    expectEmptyTrace(ctrl.replaceLayoutScreenRef(" \t ", "newref"),
                     "mm-trim: replaceLayoutScreenRef empty old trace");
    expectEmptyTrace(ctrl.replaceLayoutScreenRef("oldref", " \t "),
                     "mm-trim: replaceLayoutScreenRef empty new trace");
    expectEmptyTrace(ctrl.removeLayoutsForScreenRef(" \t "),
                     "mm-trim: removeLayoutsForScreenRef empty ref trace");
    expectEmptyTrace(ctrl.toggleSetting(" \t "), "mm-trim: toggleSetting empty key trace");
    expectEmptyTrace(ctrl.setSettingInt(" \t ", 1), "mm-trim: setSettingInt empty key trace");

    // dispatchAction malformed / whitespace-only payloads trace canonical trimmedPayload.
    const auto expectTrimmedTrace = [&](const pp::ui::TransitionResult& res,
                                        std::string_view expected,
                                        const char* label) {
        pp::require(!res.ok && resetTrace.entries().back().payload == expected, label);
    };
    expectTrimmedTrace(ctrl.dispatchAction("set_setting", " \t "), "",
                       "mm-trim: dispatch set_setting whitespace trace");
    expectTrimmedTrace(ctrl.dispatchAction("copy_setting", " \t bad \t "), "bad",
                       "mm-trim: dispatch copy_setting trimmed malformed trace");
    expectTrimmedTrace(ctrl.dispatchAction("set_setting_int", " \t cl_fov=abc \t "),
                       "cl_fov=abc", "mm-trim: dispatch set_setting_int trimmed bad int trace");
    expectTrimmedTrace(ctrl.dispatchAction("set_bind", " \t "), "",
                       "mm-trim: dispatch set_bind whitespace trace");
    expectTrimmedTrace(ctrl.dispatchAction("set_layout", " \t bad \t "), "bad",
                       "mm-trim: dispatch set_layout trimmed malformed trace");
    expectTrimmedTrace(ctrl.dispatchAction("copy_config_backup", " \t onlyone \t "), "onlyone",
                       "mm-trim: dispatch copy_config_backup trimmed malformed trace");
    // dispatchAction finish(...) path also traces canonical trimmedPayload.
    expectTrimmedTrace(ctrl.dispatchAction("no_such_action", " \t raw \t "), "raw",
                       "mm-trim: dispatch unknown action trimmed trace");
    expectTrimmedTrace(ctrl.dispatchAction("no_such_action", " \t "), "",
                       "mm-trim: dispatch unknown action whitespace trace");
    const auto navRes = ctrl.dispatchAction("credits", " \t pad \t ");
    pp::require(navRes.ok && resetTrace.entries().back().payload == "pad",
                "mm-trim: dispatch navigation trimmed trace");
    const auto backRes = ctrl.dispatchAction("back", " \t ");
    pp::require(backRes.ok && resetTrace.entries().back().payload.empty(),
                "mm-trim: dispatch back whitespace trace");
    ctrl.setFlowTrace(nullptr);
}

void testSettingsSnapshotAndConfigViewsAsciiTrimming() {
    // profile_adapter: applySettingsSnapshot / toSettingsSnapshot trim last_hunter and last_mission.
    pp::profile::GameConfig cfg;
    pp::ui::SettingsSnapshot snap;
    snap.lastHunter = " \t RexHunter \t ";
    snap.lastMission = " \t M01_Jungle \t ";
    pp::profile::applySettingsSnapshot(cfg, snap);
    pp::require(cfg.lastHunter() == "RexHunter",
                "snap-trim: applySettingsSnapshot trims lastHunter");
    pp::require(cfg.lastMission() == "M01_Jungle",
                "snap-trim: applySettingsSnapshot trims lastMission");
    const auto roundTrip = pp::profile::toSettingsSnapshot(cfg);
    pp::require(roundTrip.lastHunter == "RexHunter" && roundTrip.lastMission == "M01_Jungle",
                "snap-trim: toSettingsSnapshot returns trimmed values");

    // screen_models: buildControlsView trims bind keys and commands.
    const std::vector<pp::ui::ActiveControlBind> binds = {
        {" \t r \t ", " \t reload \t ", " \t +custom_cmd \t "},
        {"   ", "crouch", ""},
    };
    const auto controlsVm = pp::ui::buildControlsView(binds);
    bool foundReload = false;
    bool foundCustom = false;
    for (const auto& row : controlsVm.rows) {
        if (row.id == "reload") {
            foundReload = (row.subtitle == "Bound: r" && row.selected);
        } else if (row.id == "+custom_cmd") {
            foundCustom = (row.subtitle == "Custom bind: r" && row.selected);
        }
    }
    pp::require(foundReload && foundCustom,
                "cfg-view-trim: buildControlsView trims key/primary/secondary commands");

    // screen_models: buildLayoutsView trims mode/target/screenRef.
    const std::vector<pp::ui::ActiveLayoutDirective> layouts = {
        {" \t s \t ", " \t screen:mainmenu \t ", " \t mainmenu.scr \t "},
        {"s", "   ", "ignored.scr"},
    };
    const auto layoutsVm = pp::ui::buildLayoutsView(layouts);
    pp::require(layoutsVm.rows.size() == 1u &&
                    layoutsVm.rows[0].id == "screen:mainmenu" &&
                    layoutsVm.rows[0].badge == "s" &&
                    layoutsVm.rows[0].value == "mainmenu.scr" &&
                    layoutsVm.rows[0].selected,
                "cfg-view-trim: buildLayoutsView trims mode/target/screenRef");

    // screen_models: buildCvarsView trims prefixFilter and setting keys.
    const std::vector<pp::ui::ActiveCvarSetting> settings = {
        {" \t cl_fov \t ", "90"},
        {"   ", "ignored"},
        {" \t snd_music \t ", "1"},
    };
    const auto cvarsVm = pp::ui::buildCvarsView(settings, " \t cl_ \t ");
    pp::require(cvarsVm.rows.size() == 1u &&
                    cvarsVm.rows[0].id == "cl_fov" &&
                    cvarsVm.rows[0].title == "cl_fov" &&
                    cvarsVm.rows[0].badge != "Custom",
                "cfg-view-trim: buildCvarsView trims prefixFilter and setting keys");

    // screen_models: diff views and backup view trim titles/keys/targets/names/errors.
    const auto cvarsDiffVm = pp::ui::buildCvarsDiffView(
        {{" \t cl_fov \t ", std::string("90"), std::string("100")}},
        " \t Custom Cvar Diff \t ");
    pp::require(cvarsDiffVm.title == "Custom Cvar Diff" &&
                    cvarsDiffVm.rows.size() == 1u &&
                    cvarsDiffVm.rows[0].id == "cl_fov" &&
                    cvarsDiffVm.rows[0].selected,
                "cfg-view-trim: buildCvarsDiffView trims title and key");

    const auto bindsDiffVm = pp::ui::buildControlsDiffView(
        {{" \t mouse1 \t ",
          std::nullopt,
          pp::ui::ActiveControlBind{"mouse1", " \t fire \t ", " \t reload \t "}}},
        " \t Custom Bind Diff \t ");
    pp::require(bindsDiffVm.title == "Custom Bind Diff" &&
                    bindsDiffVm.rows.size() == 1u &&
                    bindsDiffVm.rows[0].id == "mouse1" &&
                    bindsDiffVm.rows[0].value == "fire / reload",
                "cfg-view-trim: buildControlsDiffView trims title, key, and commands");

    const auto layoutsDiffVm = pp::ui::buildLayoutsDiffView(
        {{" \t screen:mainmenu \t ",
          std::nullopt,
          pp::ui::ActiveLayoutDirective{" \t s \t ", "screen:mainmenu", " \t mainmenu.scr \t "}}},
        " \t Custom Layout Diff \t ");
    pp::require(layoutsDiffVm.title == "Custom Layout Diff" &&
                    layoutsDiffVm.rows.size() == 1u &&
                    layoutsDiffVm.rows[0].id == "screen:mainmenu" &&
                    layoutsDiffVm.rows[0].value == "s mainmenu.scr",
                "cfg-view-trim: buildLayoutsDiffView trims title, target, mode, and screenRef");

    const auto summaryDiffVm = pp::ui::buildConfigDiffSummaryView({}, {}, {}, " \t Diff Summary \t ");
    pp::require(summaryDiffVm.title == "Diff Summary",
                "cfg-view-trim: buildConfigDiffSummaryView trims title");

    const auto backupsVm = pp::ui::buildConfigBackupsView(
        {{" \t good_bak \t ", 2u, 1u, 0u, 0u, true, ""},
         {" \t bad_bak \t ", 0u, 0u, 0u, 0u, false, " \t bad syntax \t "},
         {"   ", 0u, 0u, 0u, 0u, true, ""}},
        " \t Saved Backups \t ");
    pp::require(backupsVm.title == "Saved Backups" &&
                    backupsVm.rows.size() == 2u &&
                    backupsVm.rows[0].id == "good_bak" &&
                    backupsVm.rows[0].value == "good_bak.cfg" &&
                    backupsVm.rows[1].id == "bad_bak" &&
                    backupsVm.rows[1].subtitle == "bad syntax",
                "cfg-view-trim: buildConfigBackupsView trims title, name, and error");
}

void testDinopediaAsciiTrimming() {
    using pp::ui::DinopediaCatalog;
    using pp::ui::StatRange8;

    pp::require(!StatRange8::parse(" \t 10 : 20 : 30 : 40 : 50 : 60 : 70 : 80 \r\n ").valid,
                "dinopedia-trim: StatRange8::parse stays strict on outer and token ASCII whitespace");
    pp::require(!StatRange8::parse("   \t\r\n  ").valid,
                "dinopedia-trim: whitespace-only StatRange8 input should be invalid");
    pp::require(!StatRange8::parse("10: :30:40:50:60:70:80").valid,
                "dinopedia-trim: whitespace-only StatRange8 token should be invalid");

    const std::string sss =
        "object Raptor:Carnivore\n"
        "{\n"
        "  set desc \"  Fast pack hunter  \"\n"
        "  set herdsize \"2:5\"\n"
        "  set weight \"100:120:130:150:105:125:135:160\"\n"
        "}\n"
        "object Compy:Herbivore\n"
        "{\n"
        "  set desc \"   \t  \"\n"
        "  set herdsize \" 4:6\"\n"
        "}\n";
    const DinopediaCatalog catalog = DinopediaCatalog::buildFromSss(sss);
    const auto* raptor = catalog.find(" \t raptor \t ");
    pp::require(raptor != nullptr &&
                    raptor->description == "Fast pack hunter" &&
                    raptor->herdSizeMin == 2 && raptor->herdSizeMax == 5 &&
                    raptor->weightLbs.valid && raptor->weightLbs.minValue() == 100 &&
                    raptor->weightLbs.maxValue() == 160,
                "dinopedia-trim: DinopediaCatalog should trim find() lookups/description and parse valid stats");

    const auto* compy = catalog.find("compy");
    pp::require(compy != nullptr && compy->description.empty() &&
                    compy->herdSizeMin == 0 && compy->herdSizeMax == 0,
                "dinopedia-trim: whitespace-only description trims empty and leading-space herdsize stays rejected");

    const auto vm = pp::ui::buildDinopediaView(catalog);
    pp::require(vm.rows.size() == 2u, "dinopedia-trim: expected 2 Dinopedia rows");
    bool sawRaptor = false;
    bool sawCompy = false;
    for (const auto& row : vm.rows) {
        if (row.id == "Raptor") {
            pp::require(row.subtitle == "Fast pack hunter",
                        "dinopedia-trim: buildDinopediaView should trim description subtitle");
            sawRaptor = true;
        } else if (row.id == "Compy") {
            pp::require(row.subtitle.empty(),
                        "dinopedia-trim: whitespace-only description should trim to empty subtitle");
            sawCompy = true;
        }
    }
    pp::require(sawRaptor && sawCompy, "dinopedia-trim: expected Raptor and Compy rows");
}

void testMenuControllerDelimitedDispatchAsciiTrimming() {
    ScopedTempDir tmp("dispatch_delim_trim");
    const auto root = pp::profile::SandboxRoot::fromPath(tmp.dir);
    pp::profile::SandboxProfileStore store(root);
    const pp::ui::CareerCatalog catalog{};
    pp::ui::MenuController ctrl(store, catalog);

    // MainMenu: bind, layout, and config backup delimited payload trimming.
    pp::require(ctrl.dispatchAction("set_bind", "  f  =  +fire  ").ok, "delim-trim: set_bind");
    pp::require(ctrl.dispatchAction("set_secondary_bind", "  f  =  +altfire  ").ok,
                "delim-trim: set_secondary_bind");
    pp::require(ctrl.dispatchAction("replace_bind_command", "  +altfire  =  +zoom  ").ok,
                "delim-trim: replace_bind_command");
    pp::require(ctrl.dispatchAction("copy_bind", "  f  =  g  ").ok,
                "delim-trim: copy_bind");
    pp::require(ctrl.dispatchAction("remap_bind", "  g  =  h  ").ok,
                "delim-trim: remap_bind");
    pp::require(ctrl.dispatchAction("swap_binds", "  f  =  h  ").ok,
                "delim-trim: swap_binds");
    const auto cfgAfterBinds = store.loadConfig();
    const auto bindHIt = std::find_if(
        cfgAfterBinds.script.entries.begin(), cfgAfterBinds.script.entries.end(),
        [](const pp::ScriptEntry& e) {
            return e.kind == pp::ScriptKind::bind && !e.args.empty() && e.args[0].text == "h";
        });
    pp::require(bindHIt != cfgAfterBinds.script.entries.end() &&
                    bindHIt->args.size() == 3u &&
                    bindHIt->args[1].text == "+fire" &&
                    bindHIt->args[2].text == "+zoom",
                "delim-trim: bind commands preserved after trimmed dispatch");

    pp::require(ctrl.dispatchAction("set_layout", "  myhud  =  s  |  screens.scr:hud  ").ok,
                "delim-trim: set_layout");
    pp::require(ctrl.dispatchAction("set_layout_mode", "  myhud  =  h  ").ok,
                "delim-trim: set_layout_mode");
    pp::require(ctrl.dispatchAction("set_layout_screen", "  myhud  =  screens.scr:hud2  ").ok,
                "delim-trim: set_layout_screen");
    pp::require(ctrl.dispatchAction("copy_layout", "  myhud  =  myhud_copy  ").ok,
                "delim-trim: copy_layout");
    pp::require(ctrl.dispatchAction("remap_layout", "  myhud_copy  =  myhud_alt  ").ok,
                "delim-trim: remap_layout");
    pp::require(ctrl.dispatchAction("swap_layouts", "  myhud  =  myhud_alt  ").ok,
                "delim-trim: swap_layouts");
    pp::require(ctrl.dispatchAction("replace_layout_screen", "  screens.scr:hud2  =  screens.scr:hud3  ").ok,
                "delim-trim: replace_layout_screen");
    pp::require(ctrl.dispatchAction("replace_layout_mode", "  h  =  s  ").ok,
                "delim-trim: replace_layout_mode");
    const auto cfgAfterLayouts = store.loadConfig();
    const auto layoutAlt = pp::profile::getLastLayoutRecord(cfgAfterLayouts.script, "myhud_alt");
    pp::require(layoutAlt.has_value() && layoutAlt->mode == "s" &&
                    layoutAlt->screenRef == "screens.scr:hud3",
                "delim-trim: layout preserved after trimmed dispatch");

    pp::require(ctrl.dispatchAction("backup_config", "cfg_a").ok, "delim-trim: backup_config");
    pp::require(ctrl.dispatchAction("copy_config_backup", "  cfg_a  =  cfg_b  ").ok,
                "delim-trim: copy_config_backup");
    pp::require(ctrl.dispatchAction("rename_config_backup", "  cfg_b  =  cfg_c  ").ok,
                "delim-trim: rename_config_backup");
    pp::require(ctrl.dispatchAction("merge_config_backup", "  cfg_c  |  keep  ").ok,
                "delim-trim: merge_config_backup");
    pp::require(!ctrl.dispatchAction("merge_config_backup", "  cfg_c  |  invalid  ").ok,
                "delim-trim: merge_config_backup rejects invalid trimmed mode");

    // ProfileSelect: hunter copy/rename/backup/episode markers delimited payload trimming.
    pp::require(ctrl.flow().transitionTo(pp::ui::ScreenId::ProfileSelect).ok,
                "delim-trim: enter profile select");
    pp::require(ctrl.dispatchAction("create", "Alice").ok, "delim-trim: create Alice");
    pp::require(ctrl.dispatchAction("copy_hunter", "  Alice  =  Bob  ").ok,
                "delim-trim: copy_hunter");
    pp::require(ctrl.dispatchAction("rename_hunter", "  Bob  =  Carol  ").ok,
                "delim-trim: rename_hunter");
    pp::require(ctrl.dispatchAction("save_episode_marker", "  Carol  :  12  =  ABCDE  ").ok,
                "delim-trim: save_episode_marker");
    pp::require(ctrl.dispatchAction("delete_episode_marker", "  Carol  :  12  ").ok,
                "delim-trim: delete_episode_marker");
    pp::require(ctrl.dispatchAction("backup_hunter", "  Carol  =  snap1  ").ok,
                "delim-trim: backup_hunter");
    pp::require(ctrl.dispatchAction("copy_hunter_backup", "  snap1  =  snap2  ").ok,
                "delim-trim: copy_hunter_backup");
    pp::require(ctrl.dispatchAction("rename_hunter_backup", "  snap2  =  snap3  ").ok,
                "delim-trim: rename_hunter_backup");
    pp::require(ctrl.dispatchAction("restore_hunter_backup", "  snap3  =  Dave  ").ok,
                "delim-trim: restore_hunter_backup");
    pp::require(ctrl.dispatchAction("select_profile", "Alice").ok, "delim-trim: reselect Alice");
    pp::require(ctrl.dispatchAction("save_active_episode_marker", "  23  =  FGHIJ  ").ok,
                "delim-trim: save_active_episode_marker");
    pp::require(ctrl.dispatchAction("delete_active_episode_marker", "  23  ").ok,
                "delim-trim: delete_active_episode_marker");
}

void testTrophyViewModelAsciiTrimming() {
    using namespace pp::ui;
    using namespace pp::profile;

    ScopedTempDir tmp("trophy_vm_trim");
    const auto root = SandboxRoot::fromPath(tmp.dir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    pp::require(ctrl.createHunter("Rex", true).ok, "trophy-vm-trim: createHunter");
    HunterProfileState state;
    state.name = "Rex";
    TrophyRecord t1;
    t1.species = "  Velociraptor  ";
    t1.sex = "  male  ";
    t1.weight = 420;
    t1.missionName = "  M1  ";
    t1.mapName = "  ZoneA  ";
    state.trophies.push_back(t1);

    TrophyRecord t2;
    t2.species = "   ";
    t2.sex = "  female  ";
    t2.weight = 180;
    t2.missionName = "   ";
    t2.mapName = "   ";
    state.trophies.push_back(t2);

    pp::require(ctrl.flow().selectProfile(state).ok, "trophy-vm-trim: selectProfile");

    const auto pbs = ctrl.buildActiveTrophyPersonalBestsViewModel();
    pp::require(pbs.has_value() && pbs->rows.size() == 2u,
                "trophy-vm-trim: personal bests rows");
    pp::require(pbs->rows[0].title == "Velociraptor",
                "trophy-vm-trim: pb species trimmed");
    pp::require(pbs->rows[0].subtitle == "420 lbs | male | M1",
                "trophy-vm-trim: pb subtitle trimmed");
    pp::require(pbs->rows[1].title == "Unknown",
                "trophy-vm-trim: pb blank species falls back to Unknown");
    pp::require(pbs->rows[1].subtitle == "180 lbs | female",
                "trophy-vm-trim: pb blank mission omitted");

    const auto filtered = ctrl.buildActiveTrophyFilteredViewModel(
        "  Velociraptor  ", "  male  ", 100, TrophySortOrder::SlotIndex);
    pp::require(filtered.has_value() && filtered->rows.size() == 1u,
                "trophy-vm-trim: filtered row count");
    pp::require(filtered->rows[0].title == "Velociraptor" &&
                    filtered->rows[0].subtitle == "420 lbs | male | M1",
                "trophy-vm-trim: filtered row fields trimmed");
    bool sawFilterLine = false;
    for (const auto& line : filtered->summaryLines) {
        if (line == "Filters: species=Velociraptor, sex=male, minWeight=100") {
            sawFilterLine = true;
        }
    }
    pp::require(sawFilterLine, "trophy-vm-trim: filtered summary line trimmed");

    const auto recent = ctrl.buildActiveTrophyRecentViewModel(2u);
    pp::require(recent.has_value() && recent->rows.size() == 2u,
                "trophy-vm-trim: recent row count");
    pp::require(recent->rows[0].title == "Unknown" &&
                    recent->rows[0].subtitle == "180 lbs | female",
                "trophy-vm-trim: recent blank row trimmed");
    pp::require(recent->rows[1].title == "Velociraptor" &&
                    recent->rows[1].subtitle == "420 lbs | male | M1",
                "trophy-vm-trim: recent named row trimmed");

    const auto speciesSummary = ctrl.buildActiveTrophySpeciesSummaryViewModel();
    pp::require(speciesSummary.has_value() && speciesSummary->rows.size() == 2u,
                "trophy-vm-trim: species summary row count");
    bool sawRaptorSummary = false;
    for (const auto& row : speciesSummary->rows) {
        if (row.title == "Velociraptor") {
            sawRaptorSummary = (row.subtitle == "Count: 1 | Best: 420 lbs | male | M1");
        }
    }
    pp::require(sawRaptorSummary, "trophy-vm-trim: species summary subtitle trimmed");

    const auto zoneSummary = ctrl.buildActiveTrophyZoneSummaryViewModel();
    pp::require(zoneSummary.has_value() && zoneSummary->rows.size() == 2u,
                "trophy-vm-trim: zone summary row count");
    bool sawZoneBestSpecies = false;
    for (const auto& row : zoneSummary->rows) {
        if (row.title == "ZoneA") {
            sawZoneBestSpecies =
                (row.subtitle == "Count: 1 | Best: Velociraptor 420 lbs | male");
        }
    }
    pp::require(sawZoneBestSpecies, "trophy-vm-trim: zone summary bestSpecies trimmed");

    const auto zoneView = ctrl.buildActiveTrophyZoneViewModel("  ZoneA  ");
    pp::require(zoneView.has_value() && zoneView->rows.size() == 1u,
                "trophy-vm-trim: zone view row count");
    bool sawZoneLine = false;
    for (const auto& line : zoneView->summaryLines) {
        if (line == "Zone: ZoneA") {
            sawZoneLine = true;
        }
    }
    pp::require(sawZoneLine, "trophy-vm-trim: zone query summary line trimmed");
    pp::require(zoneView->rows[0].title == "Velociraptor" &&
                    zoneView->rows[0].subtitle == "420 lbs | male | M1 | ZoneA",
                "trophy-vm-trim: zone view row trimmed");

    const auto overview = ctrl.buildActiveTrophyOverviewViewModel();
    pp::require(overview.has_value(), "trophy-vm-trim: overview present");
    const ScreenRow* heaviestRow = overview->findRow("overview_heaviest");
    const ScreenRow* lightestRow = overview->findRow("overview_lightest");
    pp::require(heaviestRow != nullptr &&
                    heaviestRow->subtitle == "Velociraptor 420 lbs | male | M1",
                "trophy-vm-trim: overview heaviest trimmed");
    pp::require(lightestRow != nullptr &&
                    lightestRow->subtitle == "Unknown 180 lbs | female",
                "trophy-vm-trim: overview lightest trimmed");
}

void testTrophyRoomExportAndInfoCardAsciiTrimming() {
    using namespace pp::ui;

    TrophyRecord t;
    t.species = "  Triceratops  ";
    t.sex = "  male  ";
    t.weight = 1400;
    t.missionName = "  M3  ";
    t.mapName = "  ZoneC  ";

    const auto gallery = TrophyRoomGallery::build({t});
    const auto card = gallery.buildInfoCard(0u);
    pp::require(card.has_value(), "trophy-room-trim: info card present");
    pp::require(card->species == "Triceratops", "trophy-room-trim: card species trimmed");
    pp::require(card->sexLabel == "male", "trophy-room-trim: card sex trimmed");
    pp::require(card->missionLabel == "M3", "trophy-room-trim: card mission trimmed");
    pp::require(card->mapName == "ZoneC", "trophy-room-trim: card mapName trimmed");
    bool sawMissionLine = false;
    bool sawZoneLine = false;
    for (const auto& line : card->detailLines) {
        if (line == "Mission: M3") sawMissionLine = true;
        if (line == "Zone: ZoneC") sawZoneLine = true;
    }
    pp::require(sawMissionLine, "trophy-room-trim: card detail Mission line trimmed");
    pp::require(sawZoneLine, "trophy-room-trim: card detail Zone line trimmed");

    const auto buckets = gallery.speciesSummaries();
    const std::string line = TrophyRoomGallery::formatBucketLine(
        "  Triceratops  ", buckets[0].stats, buckets[0].heaviest);
    pp::require(line.rfind("Triceratops | Count: 1", 0) == 0,
                "trophy-room-trim: formatBucketLine trims label");

    const std::string summaryText =
        TrophyRoomGallery::exportBucketSummaryText(buckets, "  Species Summary  ");
    pp::require(summaryText.rfind("Species Summary\n", 0) == 0,
                "trophy-room-trim: exportBucketSummaryText trims heading");

    const std::string blankHeadingSummary =
        TrophyRoomGallery::exportBucketSummaryText(buckets, "   \t  ");
    pp::require(blankHeadingSummary.rfind("Triceratops | Count: 1", 0) == 0,
                "trophy-room-trim: exportBucketSummaryText omits whitespace-only heading");

    const auto snapshots = TrophyRoomGallery::snapshotBuckets(buckets);
    const std::string snapshotText =
        TrophyRoomGallery::exportBucketSnapshotText(snapshots, "  Snapshot Heading  ");
    pp::require(snapshotText.rfind("Snapshot Heading\n", 0) == 0,
                "trophy-room-trim: exportBucketSnapshotText trims heading");

    const std::string blankHeadingSnapshot =
        TrophyRoomGallery::exportBucketSnapshotText(snapshots, "   \r\n ");
    pp::require(blankHeadingSnapshot.rfind("Triceratops | Count: 1", 0) == 0,
                "trophy-room-trim: exportBucketSnapshotText omits whitespace-only heading");
}

void testDiffProfileStatesAsciiTrimming() {
    using pp::profile::diffProfileStates;
    using pp::ui::HunterProfileState;

    HunterProfileState base;
    base.name = "  Alex  ";
    base.credits = 500;
    base.totalEarned = 1200;
    base.equippedWeaponId = "  rifle_1  ";
    base.equippedWeaponIds = {"  rifle_1  ", "   ", "\tbow_1\t"};
    base.ownedWeapons = {"  rifle_1  ", "  ", "bow_1"};
    base.ownedEquipment = {"\tbinos\t"};
    base.equippedEquipmentIds = {" binos "};
    base.completedMissions = {"  e1_m1  "};

    HunterProfileState other;
    other.name = "Alex";
    other.credits = 500;
    other.totalEarned = 1200;
    other.equippedWeaponId = "rifle_1";
    other.equippedWeaponIds = {"rifle_1", "bow_1"};
    other.ownedWeapons = {"rifle_1", "bow_1"};
    other.ownedEquipment = {"binos"};
    other.equippedEquipmentIds = {"binos"};
    other.completedMissions = {"e1_m1"};

    const auto same = diffProfileStates(
        base, other,
        {"  ep11.dat  ", "   \t  "},
        {"ep11.dat"});
    pp::require(same.baseName == "Alex" && same.otherName == "Alex",
                "profile-diff-trim: names trimmed");
    pp::require(same.baseEquippedWeaponId == "rifle_1" &&
                    same.otherEquippedWeaponId == "rifle_1",
                "profile-diff-trim: equippedWeaponId trimmed");
    pp::require(same.baseEquippedWeaponIds.size() == 2u &&
                    same.baseEquippedWeaponIds[0] == "rifle_1" &&
                    same.baseEquippedWeaponIds[1] == "bow_1",
                "profile-diff-trim: equippedWeaponIds trimmed and blanks omitted");
    pp::require(same.equal &&
                    !same.equippedWeaponChanged &&
                    !same.equippedWeaponsChanged &&
                    same.addedWeapons.empty() && same.removedWeapons.empty() &&
                    same.addedEquipment.empty() && same.removedEquipment.empty() &&
                    same.addedEquippedEquipment.empty() && same.removedEquippedEquipment.empty() &&
                    same.addedMissions.empty() && same.removedMissions.empty() &&
                    same.addedEpisodeMarkers.empty() && same.removedEpisodeMarkers.empty(),
                "profile-diff-trim: whitespace-equivalent states diff equal");

    HunterProfileState changed = other;
    changed.ownedWeapons.insert("  shotgun  ");
    const auto diff = diffProfileStates(base, changed, {" ep11.dat "}, {" ep11.dat ", " ep12.dat "});
    pp::require(!diff.equal &&
                    diff.addedWeapons.size() == 1u && diff.addedWeapons[0] == "shotgun" &&
                    diff.addedEpisodeMarkers.size() == 1u && diff.addedEpisodeMarkers[0] == "ep12.dat",
                "profile-diff-trim: real additions are reported trimmed");
}

void testCareerFlowAsciiTrimming() {
    using pp::ui::CareerCatalog;
    using pp::ui::CareerFlow;
    using pp::ui::ContractEntry;
    using pp::ui::HunterProfileState;
    using pp::ui::PostHuntOutcome;
    using pp::ui::ScreenId;
    using pp::ui::TrophyRecord;

    CareerCatalog catalog;
    pp::ui::ContractEntry contract;
    contract.objectName = "  Mission11  ";
    contract.displayName = "   \t  ";
    contract.description = "  Hunt a raptor  ";
    contract.dinoDesc = "\tVelociraptor\r\n";
    contract.mapName = "  Jungle  ";
    contract.timeOfDay = "  06:30  ";
    contract.rewardCredits = 300;
    contract.winTime = 120;
    catalog.contracts.push_back(contract);

    CareerFlow flow;
    HunterProfileState hunter;
    hunter.name = "  Dakota  ";
    hunter.ownedWeapons.insert("  rifle_1  ");
    hunter.ownedWeapons.insert("   \t ");
    hunter.ownedEquipment.insert("  scent_1  ");
    hunter.equippedEquipmentIds.insert("  scent_1  ");
    hunter.completedMissions.insert("  Mission00  ");
    hunter.completedMissions.insert("\r\n");
    hunter.trophies.push_back(TrophyRecord{"  Rex  ", "  male  ", 500, "  Canyon  ", "  Mission00  "});
    hunter.equippedWeaponId = "  rifle_1  ";
    pp::require(flow.selectProfile(hunter).ok, "career-trim: selectProfile succeeds");
    pp::require(flow.activeProfile()->name == "Dakota",
                "career-trim: activeProfile name is trimmed");
    pp::require(flow.activeProfile()->ownedWeapons.size() == 1u &&
                    flow.activeProfile()->ownedWeapons.count("rifle_1") == 1u &&
                    flow.activeProfile()->ownedEquipment.size() == 1u &&
                    flow.activeProfile()->ownedEquipment.count("scent_1") == 1u &&
                    flow.activeProfile()->equippedEquipmentIds.size() == 1u &&
                    flow.activeProfile()->equippedEquipmentIds.count("scent_1") == 1u &&
                    flow.activeProfile()->completedMissions.size() == 1u &&
                    flow.activeProfile()->completedMissions.count("Mission00") == 1u &&
                    flow.activeProfile()->trophies.size() == 1u &&
                    flow.activeProfile()->trophies[0].species == "Rex" &&
                    flow.activeProfile()->trophies[0].sex == "male" &&
                    flow.activeProfile()->trophies[0].mapName == "Canyon" &&
                    flow.activeProfile()->trophies[0].missionName == "Mission00",
                "career-trim: selectProfile trims sets and trophy fields and drops blank set entries");

    const auto missingContract = flow.selectContract(catalog, "  MissingContract  ");
    pp::require(!missingContract.ok &&
                    missingContract.error == "contract not found: MissingContract",
                "career-trim: selectContract trims missing contract error");
    const auto missingItem =
        flow.purchaseItem(catalog, pp::ui::StoreItem::Kind::Weapon, "  MissingWeapon  ");
    pp::require(!missingItem.ok && missingItem.error == "store item not found: MissingWeapon",
                "career-trim: purchaseItem trims missing item error");

    pp::ui::StoreItem paddedItem;
    paddedItem.kind = pp::ui::StoreItem::Kind::Weapon;
    paddedItem.id = "  rifle_1  ";
    paddedItem.ssmSource = "  weapons/rifle.ssm  ";
    paddedItem.ssmName = "  rifle  ";
    const auto check = pp::ui::validateStoreItemAssets(paddedItem, {});
    pp::require(check.itemId == "rifle_1" && check.ssmSource == "weapons/rifle.ssm" &&
                    check.ssmName == "rifle",
                "career-trim: validateStoreItemAssets trims stored item metadata");

    pp::require(flow.transitionTo(ScreenId::ContractSelect).ok,
                "career-trim: enter ContractSelect");
    pp::require(flow.selectContract(catalog, "Mission11").ok,
                "career-trim: selectContract finds padded contract");
    pp::require(flow.enterHuntBriefing().ok, "career-trim: enterHuntBriefing succeeds");

    const auto& briefing = *flow.currentBriefing();
    pp::require(briefing.hunterName == "Dakota" &&
                    briefing.contractObjectName == "Mission11" &&
                    briefing.contractDisplayName.empty() &&
                    briefing.description == "Hunt a raptor" &&
                    briefing.dinoDesc == "Velociraptor" &&
                    briefing.mapName == "Jungle" &&
                    briefing.timeOfDay == "06:30",
                "career-trim: HuntBriefingData strings trimmed and blank displayName cleared");

    pp::require(flow.transitionTo(ScreenId::Loading).ok &&
                    flow.transitionTo(ScreenId::InHunt).ok,
                "career-trim: advance to InHunt");

    PostHuntOutcome outcome;
    outcome.succeeded = true;
    outcome.missionObjectName = "  Mission11  ";
    outcome.prizeMoney = 300;
    outcome.trophy = TrophyRecord{"  Raptor  ", "  \t  ", 180, "  Jungle  ", "  Mission11  "};
    pp::require(flow.finishHunt(outcome).ok, "career-trim: finishHunt succeeds");

    pp::require(flow.lastOutcome()->missionObjectName == "Mission11",
                "career-trim: lastOutcome missionObjectName trimmed");
    pp::require(flow.activeProfile()->completedMissions.count("Mission11") == 1u,
                "career-trim: completedMissions stores trimmed mission name");
    pp::require(flow.lastOutcome()->trophy.has_value() &&
                    flow.lastOutcome()->trophy->species == "Raptor" &&
                    flow.lastOutcome()->trophy->sex == "unknown" &&
                    flow.lastOutcome()->trophy->mapName == "Jungle" &&
                    flow.lastOutcome()->trophy->missionName == "Mission11",
                "career-trim: lastOutcome trophy fields trimmed and blank sex defaulted");

    pp::MissionScript missions;
    pp::MissionSpec paddedMission;
    paddedMission.objectName = "  Mission23  ";
    paddedMission.displayName = "   \t ";
    paddedMission.mapName = "  Swamp  ";
    paddedMission.resolvedFields["desc"] = "  Track the target  ";
    paddedMission.resolvedFields["dinodesc"] = "\tStego\r\n";
    missions.missions.push_back(paddedMission);

    pp::ProjectileScript projectiles;
    pp::ProjectileSpec paddedWeapon;
    paddedWeapon.id = "  rifle_2  ";
    paddedWeapon.ui.hasUiMetadata = true;
    paddedWeapon.ui.displayName = "  Heavy Rifle  ";
    paddedWeapon.ui.description = "\tLong range\r\n";
    paddedWeapon.ui.ssmSource = "  weapons/heavy.ssm  ";
    paddedWeapon.ui.ssmName = "  heavy  ";
    projectiles.projectiles.push_back(paddedWeapon);

    pp::EquipmentScript equip;
    pp::EquipmentSpec paddedEquip;
    paddedEquip.id = "  lure_1  ";
    paddedEquip.ui.displayName = "   \t ";
    paddedEquip.ui.description = "  Draws prey  ";
    paddedEquip.ui.ssmSource = "  equip/lure.ssm  ";
    paddedEquip.ui.ssmName = "  lure  ";
    equip.items.push_back(paddedEquip);

    const CareerCatalog built = CareerCatalog::build(missions, projectiles, equip);
    pp::require(built.contracts.size() == 1u &&
                    built.contracts[0].objectName == "Mission23" &&
                    built.contracts[0].displayName == "Mission23" &&
                    built.contracts[0].mapName == "Swamp" &&
                    built.contracts[0].description == "Track the target" &&
                    built.contracts[0].dinoDesc == "Stego" &&
                    built.contracts[0].requiredBaseEpisode == 2 &&
                    built.contracts[0].requiredSubEpisode == 3,
                "career-trim: CareerCatalog::build trims contract fields and derives episode from trimmed objectName");
    pp::require(built.weapons.size() == 1u &&
                    built.weapons[0].id == "rifle_2" &&
                    built.weapons[0].displayName == "Heavy Rifle" &&
                    built.weapons[0].description == "Long range" &&
                    built.weapons[0].ssmSource == "weapons/heavy.ssm" &&
                    built.weapons[0].ssmName == "heavy",
                "career-trim: CareerCatalog::build trims weapon StoreItem fields");
    pp::require(built.equipment.size() == 1u &&
                    built.equipment[0].id == "lure_1" &&
                    built.equipment[0].displayName == "lure_1" &&
                    built.equipment[0].description == "Draws prey" &&
                    built.equipment[0].ssmSource == "equip/lure.ssm" &&
                    built.equipment[0].ssmName == "lure",
                "career-trim: CareerCatalog::build trims equipment StoreItem fields and falls back blank displayName");
}

void testScreenViewModelLookupsAndBlankEntryGating() {
    using namespace pp::ui;

    // 1) ScreenViewModel::findAction / findRow trim ASCII whitespace and reject blank queries.
    const ScreenViewModel baseVm = buildControlsView();
    pp::require(baseVm.findAction("  back  ") != nullptr &&
                    baseVm.findAction("  back  ")->id == "back",
                "vm-lookup: findAction trims ASCII whitespace");
    pp::require(baseVm.findAction("") == nullptr && baseVm.findAction("   \t\r\n") == nullptr,
                "vm-lookup: findAction rejects empty and whitespace-only ids");
    pp::require(baseVm.findRow("\t reload \r\n") != nullptr &&
                    baseVm.findRow("\t reload \r\n")->id == "reload",
                "vm-lookup: findRow trims ASCII whitespace");
    pp::require(baseVm.findRow("") == nullptr && baseVm.findRow("   \t  ") == nullptr,
                "vm-lookup: findRow rejects empty and whitespace-only ids");

    // 2) buildControlsView excludes blank-key entries from active bind count and clear_binds.
    const std::vector<ActiveControlBind> blankOnlyBinds{
        {"", "reload", ""},
        {"   \t ", "crouch", ""},
    };
    const ScreenViewModel blankControlsVm = buildControlsView(blankOnlyBinds);
    pp::require(blankControlsVm.summaryLines.size() == 1u &&
                    blankControlsVm.summaryLines[0] == "Bindings: 10",
                "controls-blank: blank-only binds omit Active key binds summary line");
    pp::require(blankControlsVm.findAction("clear_binds") == nullptr,
                "controls-blank: blank-only binds omit clear_binds action");

    const std::vector<ActiveControlBind> mixedBinds{
        {"   ", "crouch", ""},
        {" r ", "reload", ""},
    };
    const ScreenViewModel mixedControlsVm = buildControlsView(mixedBinds);
    pp::require(mixedControlsVm.summaryLines.size() == 2u &&
                    mixedControlsVm.summaryLines[1] == "Active key binds: 1",
                "controls-blank: mixed binds count only non-blank keys");
    pp::require(mixedControlsVm.findAction("clear_binds") != nullptr,
                "controls-blank: mixed binds expose clear_binds action");

    // 3) buildLayoutsView omits clear_layouts when all entries have blank targets.
    const std::vector<ActiveLayoutDirective> blankOnlyLayouts{
        {"s", "", "mainmenu.scr"},
        {"h", "   \t ", "screens.scr:credits"},
    };
    const ScreenViewModel blankLayoutsVm = buildLayoutsView(blankOnlyLayouts);
    pp::require(blankLayoutsVm.rows.empty() &&
                    !blankLayoutsVm.summaryLines.empty() &&
                    blankLayoutsVm.summaryLines[0] == "Active layout directives: 0",
                "layouts-blank: blank-only directives produce 0 rows and count 0");
    pp::require(blankLayoutsVm.findAction("clear_layouts") == nullptr,
                "layouts-blank: blank-only directives omit clear_layouts action");
}

void testSandboxScriptLookupTrimmingAndBlankGuards() {
    using namespace pp::profile;

    // 1) `set` helpers trim ASCII whitespace and reject blank keys/prefixes on removal.
    pp::SaveScript setScript;
    upsertSetRecord(setScript, "cl_hud", "1", false);
    upsertSetInt(setScript, "cl_fov", 90, false);
    upsertSetRecord(setScript, "snd_music", "1", false);

    pp::require(getLastSetValue(setScript, "  cl_hud \t") == std::optional<std::string>("1"),
                "sandbox-trim: getLastSetValue trims ASCII whitespace");
    pp::require(!getLastSetValue(setScript, "").has_value() &&
                    !getLastSetValue(setScript, "   \t\r\n").has_value(),
                "sandbox-trim: getLastSetValue returns nullopt on blank keys");
    pp::require(getLastSetInt(setScript, "\t cl_fov \r\n") == std::optional<std::int32_t>(90),
                "sandbox-trim: getLastSetInt trims ASCII whitespace");
    pp::require(!getLastSetInt(setScript, "   ").has_value(),
                "sandbox-trim: getLastSetInt returns nullopt on blank keys");
    pp::require(hasSetKey(setScript, "  snd_music  ") && !hasSetKey(setScript, "   "),
                "sandbox-trim: hasSetKey trims and rejects blank keys");
    pp::require(findSetKeysWithPrefix(setScript, "  cl_  ").size() == 2u &&
                    countSetKeysWithPrefix(setScript, "\tcl_\n") == 2u,
                "sandbox-trim: prefix lookup/count trim ASCII whitespace");
    pp::require(findSetKeysWithPrefix(setScript, "   \t ").size() == 3u,
                "sandbox-trim: whitespace-only prefix matches all active set keys");
    pp::require(!removeSetRecord(setScript, "   \t") &&
                    removeSetKeysWithPrefix(setScript, "   \r\n") == 0u,
                "sandbox-trim: blank set removal queries are no-ops");
    pp::require(removeSetRecord(setScript, "  snd_music  ") && !hasSetKey(setScript, "snd_music"),
                "sandbox-trim: removeSetRecord trims ASCII whitespace");
    pp::require(removeSetKeysWithPrefix(setScript, "  cl_ ") == 2u &&
                    countSetRecords(setScript) == 0u,
                "sandbox-trim: removeSetKeysWithPrefix trims ASCII whitespace");

    // 2) `bind` helpers trim ASCII whitespace and reject blank keys/commands.
    pp::SaveScript bindScript;
    upsertBindRecord(bindScript, "w", "forward", "", true);
    upsertBindRecord(bindScript, "r", "reload", "crouch", true);

    pp::require(findBindRecords(bindScript, "  r \t").size() == 1u &&
                    getLastBindRecord(bindScript, "  r  ").has_value() &&
                    getLastBindRecord(bindScript, "  r  ")->primaryCommand == "reload",
                "sandbox-trim: bind key lookup trims ASCII whitespace");
    pp::require(findBindRecords(bindScript, "   \t ").empty() &&
                    !getLastBindRecord(bindScript, "").has_value(),
                "sandbox-trim: bind key lookup returns empty on blank queries");
    pp::require(findBindKeysForCommand(bindScript, "  crouch  ") == std::vector<std::string>{"r"} &&
                    isCommandBound(bindScript, "\t reload \r\n") &&
                    countBindsForCommand(bindScript, "  forward ") == 1u,
                "sandbox-trim: bind command queries trim ASCII whitespace");
    pp::require(findBindKeysForCommand(bindScript, "   ").empty() &&
                    !isCommandBound(bindScript, "   \t") &&
                    countBindsForCommand(bindScript, "\r\n") == 0u,
                "sandbox-trim: bind command queries reject blank input");
    pp::require(!removeBindRecord(bindScript, "   ") &&
                    removeBindsForCommand(bindScript, "  \t ") == 0u,
                "sandbox-trim: blank bind removals are no-ops");
    pp::require(removeBindsForCommand(bindScript, "  reload  ") == 1u &&
                    getLastBindRecord(bindScript, "r")->primaryCommand == "crouch",
                "sandbox-trim: removeBindsForCommand trims ASCII whitespace and promotes secondary");
    pp::require(removeBindRecord(bindScript, "  w  ") && !getLastBindRecord(bindScript, "w").has_value(),
                "sandbox-trim: removeBindRecord trims ASCII whitespace");

    // 3) `layout` helpers trim ASCII whitespace and reject blank targets/modes/screenRefs.
    pp::SaveScript layoutScript;
    upsertLayoutRecord(layoutScript, "s", "main", "mainmenu.scr", false);
    upsertLayoutRecord(layoutScript, "h", "credits", "screens.scr:credits", false);

    pp::require(findLayoutRecords(layoutScript, "  main \t").size() == 1u &&
                    getLastLayoutRecord(layoutScript, "  credits  ").has_value() &&
                    hasLayoutTarget(layoutScript, "\t main \n"),
                "sandbox-trim: layout target lookup trims ASCII whitespace");
    pp::require(findLayoutRecords(layoutScript, "   ").empty() &&
                    !hasLayoutTarget(layoutScript, "  \t\r\n"),
                "sandbox-trim: layout target lookup rejects blank queries");
    pp::require(findLayoutTargetsForMode(layoutScript, "  s  ") == std::vector<std::string>{"main"} &&
                    findLayoutTargetsForScreenRef(layoutScript, "  screens.scr:credits ") ==
                        std::vector<std::string>{"credits"} &&
                    isScreenRefUsed(layoutScript, "  mainmenu.scr  ") &&
                    countLayoutsForScreenRef(layoutScript, "\t mainmenu.scr ") == 1u &&
                    countLayoutsForMode(layoutScript, "  h ") == 1u,
                "sandbox-trim: layout mode/screenRef queries trim ASCII whitespace");
    pp::require(findLayoutTargetsForMode(layoutScript, "   ").empty() &&
                    findLayoutTargetsForScreenRef(layoutScript, "   ").empty() &&
                    !isScreenRefUsed(layoutScript, "   ") &&
                    countLayoutsForScreenRef(layoutScript, "   ") == 0u &&
                    countLayoutsForMode(layoutScript, "   ") == 0u,
                "sandbox-trim: layout mode/screenRef queries reject blank input");
    pp::require(!removeLayoutRecord(layoutScript, "   ") &&
                    removeLayoutsForMode(layoutScript, "   ") == 0u &&
                    removeLayoutsForScreenRef(layoutScript, "   ") == 0u,
                "sandbox-trim: blank layout removals are no-ops");
    pp::require(removeLayoutsForMode(layoutScript, "  h  ") == 1u &&
                    !hasLayoutTarget(layoutScript, "credits"),
                "sandbox-trim: removeLayoutsForMode trims ASCII whitespace");
    pp::require(removeLayoutsForScreenRef(layoutScript, "  mainmenu.scr  ") == 1u &&
                    countLayoutRecords(layoutScript) == 0u,
                "sandbox-trim: removeLayoutsForScreenRef trims ASCII whitespace");
}

void testMenuControllerSettingsAndBindLookupTrimming() {
    using namespace pp::profile;
    using namespace pp::ui;

    ScopedTempDir tmp("menu_controller_settings_bind_trim");
    const SandboxRoot root = SandboxRoot::fromPath(tmp.dir);
    const SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // 1) boundKeysForCommand / isControlCommandBound / controlBindCountForCommand trim ASCII whitespace.
    pp::require(ctrl.setControlBind("f", "  fire_primary  ", "  fire_alt  ").ok,
                "ctrl-trim: seed bind with padded commands");
    pp::require(ctrl.boundKeysForCommand("  fire_primary \t").size() == 1u &&
                    ctrl.boundKeysForCommand("  fire_primary \t")[0] == "f" &&
                    ctrl.isControlCommandBound("\tfire_alt ") &&
                    ctrl.controlBindCountForCommand(" fire_alt ") == 1u,
                "ctrl-trim: command queries trim ASCII whitespace on query and stored commands");
    pp::require(ctrl.boundKeysForCommand("   \t ").empty() &&
                    !ctrl.isControlCommandBound("   ") &&
                    ctrl.controlBindCountForCommand("\t") == 0u,
                "ctrl-trim: command queries reject blank/whitespace-only input");

    // 2) toggleSetting trims ASCII whitespace and rejects blank keys.
    pp::require(!ctrl.toggleSetting("   \t ").ok,
                "ctrl-trim: toggleSetting rejects blank key");
    const bool hudBefore = ctrl.loadSettings().hudEnabled;
    pp::require(ctrl.toggleSetting("  cl_hud \t ").ok &&
                    ctrl.loadSettings().hudEnabled == !hudBefore &&
                    ctrl.lastStatusMessage().find("Toggled cl_hud to ") == 0,
                "ctrl-trim: toggleSetting trims ASCII whitespace");

    // 3) setSettingInt trims ASCII whitespace and rejects blank keys.
    pp::require(!ctrl.setSettingInt("   ", 95).ok,
                "ctrl-trim: setSettingInt rejects blank key");
    pp::require(ctrl.setSettingInt("\t cl_fov  ", 95).ok &&
                    ctrl.loadSettings().fov == 95 &&
                    ctrl.lastStatusMessage() == "Set cl_fov to 95",
                "ctrl-trim: setSettingInt trims ASCII whitespace");

    // 4) resetSingleSetting trims ASCII whitespace instead of throwing on upsert.
    pp::require(!ctrl.resetSingleSetting("  \t ").ok,
                "ctrl-trim: resetSingleSetting rejects blank key");
    pp::require(ctrl.resetSingleSetting("  cl_fov  ").ok &&
                    ctrl.loadSettings().fov == SettingsSnapshot{}.fov &&
                    ctrl.lastStatusMessage() == "Reset cl_fov to default",
                "ctrl-trim: resetSingleSetting trims ASCII whitespace");
    pp::require(!ctrl.resetSingleSetting("  no_such_cvar  ").ok &&
                    ctrl.lastStatusMessage() ==
                        "unknown or non-defaulted setting: no_such_cvar",
                "ctrl-trim: resetSingleSetting reports trimmed unknown key");
}

void testMenuControllerSettingAndBindMutatorTrimming() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::MenuController;

    const auto tempRoot = std::filesystem::temp_directory_path() /
                          "pp_menus_saves_ctrl_mutator_trim_test";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    std::filesystem::create_directories(tempRoot, ec);

    const SandboxRoot sandbox = SandboxRoot::fromPath(tempRoot.string());
    SandboxProfileStore store(sandbox);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // 1) Setting mutators trim ASCII whitespace instead of throwing on upsert.
    pp::require(!ctrl.setSetting("  \t ", "val").ok,
                "ctrl-mut-trim: setSetting rejects blank key");
    pp::require(ctrl.setSetting("  custom_a  ", "alpha").ok &&
                    ctrl.lastStatusMessage() == "Set custom_a to alpha" &&
                    ctrl.hasSettingKey("custom_a"),
                "ctrl-mut-trim: setSetting trims ASCII whitespace");
    pp::require(!ctrl.copySetting("  custom_a ", " \t ").ok,
                "ctrl-mut-trim: copySetting rejects blank destination");
    pp::require(ctrl.copySetting("  custom_a  ", "\tcustom_b  ").ok &&
                    ctrl.lastStatusMessage() == "Copied setting custom_a to custom_b" &&
                    ctrl.hasSettingKey("custom_b"),
                "ctrl-mut-trim: copySetting trims ASCII whitespace");
    pp::require(ctrl.renameSetting("  custom_b ", "  custom_c  ").ok &&
                    ctrl.lastStatusMessage() == "Renamed setting custom_b to custom_c" &&
                    !ctrl.hasSettingKey("custom_b") &&
                    ctrl.hasSettingKey("custom_c"),
                "ctrl-mut-trim: renameSetting trims ASCII whitespace");
    pp::require(ctrl.swapSettings("  custom_a ", "  custom_c  ").ok &&
                    ctrl.lastStatusMessage() == "Swapped settings custom_a and custom_c",
                "ctrl-mut-trim: swapSettings trims ASCII whitespace");
    pp::require(ctrl.toggleSettingBool("  custom_flag  ").ok &&
                    ctrl.lastStatusMessage() == "Toggled custom_flag to 1",
                "ctrl-mut-trim: toggleSettingBool trims ASCII whitespace");
    pp::require(ctrl.removeSetting("  custom_flag  ").ok &&
                    ctrl.lastStatusMessage() == "Removed setting custom_flag" &&
                    !ctrl.hasSettingKey("custom_flag"),
                "ctrl-mut-trim: removeSetting trims ASCII whitespace");

    // 2) Bind mutators trim keys/commands instead of throwing on upsert.
    pp::require(!ctrl.setControlBind("  \t ", "+fire").ok,
                "ctrl-mut-trim: setControlBind rejects blank key");
    pp::require(ctrl.setControlBind("  mouse1  ", "  +fire  ", "  +altfire  ").ok &&
                    ctrl.lastStatusMessage() == "Bound mouse1 to +fire" &&
                    ctrl.hasControlBind("mouse1"),
                "ctrl-mut-trim: setControlBind trims key and commands");
    const auto cmds = ctrl.boundControlCommands();
    pp::require(cmds.size() == 2u && cmds[0] == "+fire" && cmds[1] == "+altfire",
                "ctrl-mut-trim: boundControlCommands returns trimmed unique commands");
    pp::require(ctrl.setSecondaryControlBind("  mouse1  ", "  +zoom  ").ok &&
                    ctrl.lastStatusMessage() == "Set secondary bind for mouse1 to +zoom",
                "ctrl-mut-trim: setSecondaryControlBind trims key and command");
    pp::require(ctrl.promoteSecondaryControlBind("  mouse1  ").ok &&
                    ctrl.lastStatusMessage() == "Promoted secondary bind for mouse1",
                "ctrl-mut-trim: promoteSecondaryControlBind trims key");
    pp::require(ctrl.setSecondaryControlBind("mouse1", "+reload").ok &&
                    ctrl.clearSecondaryControlBind("  mouse1  ").ok &&
                    ctrl.lastStatusMessage() == "Cleared secondary bind for mouse1",
                "ctrl-mut-trim: clearSecondaryControlBind trims key");
    pp::require(ctrl.copyControlBind("  mouse1  ", "  mouse2  ").ok &&
                    ctrl.lastStatusMessage() == "Copied bind mouse1 to mouse2" &&
                    ctrl.hasControlBind("mouse2"),
                "ctrl-mut-trim: copyControlBind trims keys");
    pp::require(ctrl.remapControlBind("  mouse2  ", "  mouse3  ").ok &&
                    ctrl.lastStatusMessage() == "Remapped mouse2 to mouse3" &&
                    ctrl.hasControlBind("mouse3"),
                "ctrl-mut-trim: remapControlBind trims keys");
    pp::require(ctrl.swapControlBinds("  mouse1  ", "  mouse3  ").ok &&
                    ctrl.lastStatusMessage() == "Swapped binds mouse1 and mouse3",
                "ctrl-mut-trim: swapControlBinds trims keys");
    pp::require(ctrl.replaceControlCommand("  +zoom  ", "  +scope  ").ok &&
                    ctrl.lastStatusMessage() ==
                        "Replaced +zoom with +scope (2 slot(s) updated)",
                "ctrl-mut-trim: replaceControlCommand trims commands");
    pp::require(ctrl.unbindControlCommand("  +scope  ").ok &&
                    ctrl.lastStatusMessage() ==
                        "Unbound +scope (2 bind(s) updated)" &&
                    ctrl.controlBindCount() == 0u,
                "ctrl-mut-trim: unbindControlCommand trims command");
    pp::require(ctrl.setControlBind("f", "+use").ok &&
                    ctrl.removeControlBind("  f  ").ok &&
                    ctrl.lastStatusMessage() == "Unbound key f" &&
                    !ctrl.hasControlBind("f"),
                "ctrl-mut-trim: removeControlBind trims key");

    std::filesystem::remove_all(tempRoot, ec);
}

void testMenuControllerLayoutMutatorTrimming() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::MenuController;

    const auto tempRoot = std::filesystem::temp_directory_path() /
                          "pp_menus_saves_ctrl_layout_mut_trim_test";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    std::filesystem::create_directories(tempRoot);

    const SandboxRoot sandbox = SandboxRoot::fromPath(tempRoot.string());
    SandboxProfileStore store(sandbox);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // Blank/whitespace-only inputs are rejected cleanly.
    pp::require(!ctrl.setLayoutDirective("  \t ", "tgt", "scr").ok,
                "ctrl-layout-mut-trim: setLayoutDirective rejects blank mode");
    pp::require(!ctrl.setLayoutDirective("s", "  \t ", "scr").ok,
                "ctrl-layout-mut-trim: setLayoutDirective rejects blank target");
    pp::require(!ctrl.setLayoutDirective("s", "tgt", "  \t ").ok,
                "ctrl-layout-mut-trim: setLayoutDirective rejects blank screenRef");
    pp::require(!ctrl.removeLayoutDirective("  \t ").ok,
                "ctrl-layout-mut-trim: removeLayoutDirective rejects blank target");
    pp::require(!ctrl.setLayoutMode("  \t ", "h").ok,
                "ctrl-layout-mut-trim: setLayoutMode rejects blank target");
    pp::require(!ctrl.setLayoutMode("tgt", "  \t ").ok,
                "ctrl-layout-mut-trim: setLayoutMode rejects blank mode");
    pp::require(!ctrl.setLayoutScreenRef("  \t ", "scr2").ok,
                "ctrl-layout-mut-trim: setLayoutScreenRef rejects blank target");
    pp::require(!ctrl.setLayoutScreenRef("tgt", "  \t ").ok,
                "ctrl-layout-mut-trim: setLayoutScreenRef rejects blank screenRef");
    pp::require(!ctrl.copyLayoutDirective("  \t ", "dst").ok,
                "ctrl-layout-mut-trim: copyLayoutDirective rejects blank src");
    pp::require(!ctrl.copyLayoutDirective("src", "  \t ").ok,
                "ctrl-layout-mut-trim: copyLayoutDirective rejects blank dst");
    pp::require(!ctrl.remapLayoutTarget("  \t ", "dst").ok,
                "ctrl-layout-mut-trim: remapLayoutTarget rejects blank oldTarget");
    pp::require(!ctrl.remapLayoutTarget("src", "  \t ").ok,
                "ctrl-layout-mut-trim: remapLayoutTarget rejects blank newTarget");
    pp::require(!ctrl.swapLayoutTargets("  \t ", "b").ok,
                "ctrl-layout-mut-trim: swapLayoutTargets rejects blank targetA");
    pp::require(!ctrl.swapLayoutTargets("a", "  \t ").ok,
                "ctrl-layout-mut-trim: swapLayoutTargets rejects blank targetB");
    pp::require(!ctrl.replaceLayoutScreenRef("  \t ", "new").ok,
                "ctrl-layout-mut-trim: replaceLayoutScreenRef rejects blank old");
    pp::require(!ctrl.replaceLayoutScreenRef("old", "  \t ").ok,
                "ctrl-layout-mut-trim: replaceLayoutScreenRef rejects blank new");
    pp::require(!ctrl.replaceLayoutMode("  \t ", "h").ok,
                "ctrl-layout-mut-trim: replaceLayoutMode rejects blank old");
    pp::require(!ctrl.replaceLayoutMode("s", "  \t ").ok,
                "ctrl-layout-mut-trim: replaceLayoutMode rejects blank new");
    pp::require(!ctrl.toggleLayoutMode("  \t ").ok,
                "ctrl-layout-mut-trim: toggleLayoutMode rejects blank target");
    pp::require(!ctrl.restoreAuthenticLayout("  \t ").ok,
                "ctrl-layout-mut-trim: restoreAuthenticLayout rejects blank target");
    pp::require(!ctrl.removeLayoutsForMode("  \t ").ok,
                "ctrl-layout-mut-trim: removeLayoutsForMode rejects blank mode");
    pp::require(!ctrl.removeLayoutsForScreenRef("  \t ").ok,
                "ctrl-layout-mut-trim: removeLayoutsForScreenRef rejects blank screenRef");

    // All 13 layout mutators trim ASCII whitespace before validating/persisting.
    pp::require(ctrl.setLayoutDirective("  s  ", "\tpanel_a  ", "  screens.scr:a  ").ok &&
                    ctrl.lastStatusMessage() == "Set layout panel_a (s screens.scr:a)" &&
                    ctrl.hasLayoutTarget("panel_a"),
                "ctrl-layout-mut-trim: setLayoutDirective trims args");
    pp::require(ctrl.setLayoutMode("  panel_a  ", "  h  ").ok &&
                    ctrl.lastStatusMessage() == "Set layout mode for panel_a to h",
                "ctrl-layout-mut-trim: setLayoutMode trims args");
    pp::require(ctrl.setLayoutScreenRef("  panel_a  ", "  screens.scr:b  ").ok &&
                    ctrl.lastStatusMessage() ==
                        "Set layout screenRef for panel_a to screens.scr:b",
                "ctrl-layout-mut-trim: setLayoutScreenRef trims args");
    pp::require(ctrl.copyLayoutDirective("  panel_a  ", "  panel_b  ").ok &&
                    ctrl.lastStatusMessage() == "Copied layout from panel_a to panel_b" &&
                    ctrl.hasLayoutTarget("panel_b"),
                "ctrl-layout-mut-trim: copyLayoutDirective trims args");
    pp::require(ctrl.remapLayoutTarget("  panel_b  ", "  panel_c  ").ok &&
                    ctrl.lastStatusMessage() == "Remapped layout from panel_b to panel_c" &&
                    !ctrl.hasLayoutTarget("panel_b") &&
                    ctrl.hasLayoutTarget("panel_c"),
                "ctrl-layout-mut-trim: remapLayoutTarget trims args");
    pp::require(ctrl.swapLayoutTargets("  panel_a  ", "  panel_c  ").ok &&
                    ctrl.lastStatusMessage() == "Swapped layouts panel_a <-> panel_c",
                "ctrl-layout-mut-trim: swapLayoutTargets trims args");
    pp::require(ctrl.replaceLayoutScreenRef("  screens.scr:b  ", "  screens.scr:c  ").ok &&
                    ctrl.lastStatusMessage() ==
                        "Replaced 2 layout screenRef(s) screens.scr:b -> screens.scr:c",
                "ctrl-layout-mut-trim: replaceLayoutScreenRef trims args");
    pp::require(ctrl.replaceLayoutMode("  h  ", "  s  ").ok &&
                    ctrl.lastStatusMessage() == "Replaced 2 layout mode(s) h -> s",
                "ctrl-layout-mut-trim: replaceLayoutMode trims args");
    pp::require(ctrl.toggleLayoutMode("  panel_a  ").ok &&
                    ctrl.lastStatusMessage() == "Toggled layout mode for panel_a to h",
                "ctrl-layout-mut-trim: toggleLayoutMode trims target");
    pp::require(ctrl.removeLayoutsForMode("  h  ").ok &&
                    ctrl.lastStatusMessage() == "Removed 1 layout directive(s) for mode h" &&
                    !ctrl.hasLayoutTarget("panel_a") &&
                    ctrl.hasLayoutTarget("panel_c"),
                "ctrl-layout-mut-trim: removeLayoutsForMode trims mode");
    pp::require(ctrl.removeLayoutsForScreenRef("  screens.scr:c  ").ok &&
                    ctrl.lastStatusMessage() ==
                        "Removed 1 layout directive(s) for screens.scr:c" &&
                    ctrl.layoutCount() == 0u,
                "ctrl-layout-mut-trim: removeLayoutsForScreenRef trims screenRef");
    pp::require(ctrl.restoreAuthenticLayout("  screen:mainmenu  ").ok &&
                    ctrl.lastStatusMessage() ==
                        "Restored authentic layout for screen:mainmenu (s mainmenu.scr)" &&
                    ctrl.hasLayoutTarget("screen:mainmenu"),
                "ctrl-layout-mut-trim: restoreAuthenticLayout trims target");
    pp::require(ctrl.removeLayoutDirective("  screen:mainmenu  ").ok &&
                    ctrl.lastStatusMessage() == "Removed layout for screen:mainmenu" &&
                    ctrl.layoutCount() == 0u,
                "ctrl-layout-mut-trim: removeLayoutDirective trims target");

    std::filesystem::remove_all(tempRoot, ec);
}

void testMenuControllerConfigBackupAndPrefixTrimming() {
    using namespace pp::profile;
    using namespace pp::ui;

    const std::filesystem::path tempRoot =
        std::filesystem::temp_directory_path() / "pp_menus_saves_ctrl_cfg_backup_trim";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    std::filesystem::create_directories(tempRoot);

    SandboxRoot root = SandboxRoot::fromPath(tempRoot);
    SandboxProfileStore store(root);
    GameConfig seed;
    seed.setFov(82);
    seed.setHudEnabled(true);
    upsertSetRecord(seed.script, "cl_custom", "val1", true);
    upsertSetRecord(seed.script, "snd_music", "1", false);
    store.saveConfig(seed);

    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    // Blank / whitespace-only guards.
    pp::require(!ctrl.backupConfig(" \t ").ok, "ctrl-cfg-backup-trim: backupConfig rejects blank");
    pp::require(!ctrl.restoreConfig(" \t ").ok, "ctrl-cfg-backup-trim: restoreConfig rejects blank");
    pp::require(!ctrl.deleteConfigBackup(" \t ").ok,
                "ctrl-cfg-backup-trim: deleteConfigBackup rejects blank");
    pp::require(!ctrl.configBackupExists(" \t "),
                "ctrl-cfg-backup-trim: configBackupExists rejects blank");
    pp::require(!ctrl.copyConfigBackup(" \t ", "dst").ok &&
                    !ctrl.copyConfigBackup("src", " \t ").ok,
                "ctrl-cfg-backup-trim: copyConfigBackup rejects blank args");
    pp::require(!ctrl.renameConfigBackup(" \t ", "dst").ok &&
                    !ctrl.renameConfigBackup("src", " \t ").ok,
                "ctrl-cfg-backup-trim: renameConfigBackup rejects blank args");
    pp::require(!ctrl.loadConfigBackupSummary(" \t ").has_value(),
                "ctrl-cfg-backup-trim: loadConfigBackupSummary rejects blank");
    pp::require(!ctrl.loadConfigBackup(" \t ").has_value(),
                "ctrl-cfg-backup-trim: loadConfigBackup rejects blank");
    pp::require(!ctrl.buildConfigBackupDiffViewModel(" \t ").has_value(),
                "ctrl-cfg-backup-trim: buildConfigBackupDiffViewModel rejects blank");
    pp::require(!ctrl.buildConfigBackupsDiffViewModel(" \t ", "b").has_value() &&
                    !ctrl.buildConfigBackupsDiffViewModel("a", " \t ").has_value(),
                "ctrl-cfg-backup-trim: buildConfigBackupsDiffViewModel rejects blank args");
    pp::require(!ctrl.buildConfigBackupDefaultsDiffViewModel(" \t ").has_value(),
                "ctrl-cfg-backup-trim: buildConfigBackupDefaultsDiffViewModel rejects blank");
    pp::require(!ctrl.mergeConfigFromBackup(" \t ").ok,
                "ctrl-cfg-backup-trim: mergeConfigFromBackup rejects blank");
    pp::require(!ctrl.removeSettingsWithPrefix(" \t ").ok,
                "ctrl-cfg-backup-trim: removeSettingsWithPrefix rejects blank");

    // ASCII whitespace trimming across all config backup helpers.
    pp::require(ctrl.backupConfig("  base  ").ok &&
                    ctrl.lastStatusMessage() == "Backed up config to base" &&
                    ctrl.configBackupExists("  base\t "),
                "ctrl-cfg-backup-trim: backupConfig and configBackupExists trim name");
    const auto summary = ctrl.loadConfigBackupSummary("  base  ");
    pp::require(summary.has_value() && summary->valid && summary->name == "base",
                "ctrl-cfg-backup-trim: loadConfigBackupSummary trims name");
    pp::require(ctrl.loadConfigBackup("  base  ").has_value(),
                "ctrl-cfg-backup-trim: loadConfigBackup trims name");
    const auto diffVm = ctrl.buildConfigBackupDiffViewModel("  base  ");
    pp::require(diffVm.has_value() && diffVm->title == "Config Differences vs base",
                "ctrl-cfg-backup-trim: buildConfigBackupDiffViewModel trims name");
    const auto defDiffVm = ctrl.buildConfigBackupDefaultsDiffViewModel("  base  ");
    pp::require(defDiffVm.has_value() &&
                    defDiffVm->title == "Config Backup Differences From Defaults: base",
                "ctrl-cfg-backup-trim: buildConfigBackupDefaultsDiffViewModel trims name");

    pp::require(ctrl.copyConfigBackup("  base  ", "  copy1  ").ok &&
                    ctrl.lastStatusMessage() == "Copied config backup base to copy1" &&
                    ctrl.configBackupExists("copy1"),
                "ctrl-cfg-backup-trim: copyConfigBackup trims args");
    const auto pairDiffVm = ctrl.buildConfigBackupsDiffViewModel("  base  ", "  copy1  ");
    pp::require(pairDiffVm.has_value() &&
                    pairDiffVm->title == "Config Backup Differences: base vs copy1",
                "ctrl-cfg-backup-trim: buildConfigBackupsDiffViewModel trims args");
    pp::require(ctrl.renameConfigBackup("  copy1  ", "  alt  ").ok &&
                    ctrl.lastStatusMessage() == "Renamed config backup copy1 to alt" &&
                    !ctrl.configBackupExists("copy1") && ctrl.configBackupExists("alt"),
                "ctrl-cfg-backup-trim: renameConfigBackup trims args");

    // Prefix lookup & removal trimming.
    pp::require(ctrl.settingKeysWithPrefix("  cl_  ").size() == 3u,
                "ctrl-cfg-backup-trim: settingKeysWithPrefix trims prefix");
    pp::require(ctrl.removeSettingsWithPrefix("  cl_  ").ok &&
                    ctrl.lastStatusMessage() == "Removed 3 setting(s) with prefix cl_" &&
                    ctrl.settingKeysWithPrefix("cl_").empty(),
                "ctrl-cfg-backup-trim: removeSettingsWithPrefix trims prefix");

    // Merge & restore from trimmed backup name.
    pp::require(ctrl.mergeConfigFromBackup("  alt  ", true).ok &&
                    ctrl.settingKeysWithPrefix("cl_").size() == 3u,
                "ctrl-cfg-backup-trim: mergeConfigFromBackup trims name");
    pp::require(ctrl.restoreConfig("  base  ").ok &&
                    ctrl.lastStatusMessage() == "Restored config from base",
                "ctrl-cfg-backup-trim: restoreConfig trims name");
    pp::require(ctrl.deleteConfigBackup("  alt  ").ok &&
                    ctrl.lastStatusMessage() == "Deleted config backup alt" &&
                    !ctrl.configBackupExists("alt"),
                "ctrl-cfg-backup-trim: deleteConfigBackup trims name");

    std::filesystem::remove_all(tempRoot, ec);
}

void testMenuControllerProfileBackupAndEpisodeMarkerTrimming() {
    using namespace pp::profile;
    using namespace pp::ui;

    const std::filesystem::path tempRoot =
        std::filesystem::temp_directory_path() / "pp_menus_saves_ctrl_prof_backup_ep_trim";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    std::filesystem::create_directories(tempRoot);

    SandboxRoot root = SandboxRoot::fromPath(tempRoot);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController ctrl(store, catalog);

    pp::require(ctrl.createHunter("Rex").ok, "ctrl-prof-ep-trim: createHunter Rex");

    // Blank / whitespace-only guards.
    pp::require(ctrl.listHunterEpisodeMarkers(" \t ").empty(),
                "ctrl-prof-ep-trim: listHunterEpisodeMarkers rejects blank");
    pp::require(!ctrl.loadHunterEpisodeMarker(" \t ", 1, 1).has_value(),
                "ctrl-prof-ep-trim: loadHunterEpisodeMarker rejects blank");
    pp::require(!ctrl.buildHunterEpisodeMarkersViewModel(" \t ").has_value(),
                "ctrl-prof-ep-trim: buildHunterEpisodeMarkersViewModel rejects blank");
    pp::require(ctrl.listHunterBackupEpisodeMarkers(" \t ").empty(),
                "ctrl-prof-ep-trim: listHunterBackupEpisodeMarkers rejects blank");
    pp::require(!ctrl.loadHunterBackupEpisodeMarker(" \t ", 1, 1).has_value(),
                "ctrl-prof-ep-trim: loadHunterBackupEpisodeMarker rejects blank");
    pp::require(!ctrl.buildProfileBackupEpisodeMarkersViewModel(" \t ").has_value(),
                "ctrl-prof-ep-trim: buildProfileBackupEpisodeMarkersViewModel rejects blank");
    pp::require(!ctrl.saveHunterEpisodeMarker(" \t ", 1, 1, "ABCDE").ok,
                "ctrl-prof-ep-trim: saveHunterEpisodeMarker rejects blank hunter");
    pp::require(!ctrl.deleteHunterEpisodeMarker(" \t ", 1, 1).ok,
                "ctrl-prof-ep-trim: deleteHunterEpisodeMarker rejects blank hunter");
    pp::require(!ctrl.clearHunterEpisodeMarkers(" \t ").ok,
                "ctrl-prof-ep-trim: clearHunterEpisodeMarkers rejects blank hunter");
    pp::require(!ctrl.backupHunter(" \t ", "snap1").ok &&
                    !ctrl.backupHunter("Rex", " \t ").ok,
                "ctrl-prof-ep-trim: backupHunter rejects blank args");
    pp::require(!ctrl.restoreHunterBackup(" \t ", "Rex").ok &&
                    !ctrl.restoreHunterBackup("snap1", " \t ").ok,
                "ctrl-prof-ep-trim: restoreHunterBackup rejects blank args");
    pp::require(!ctrl.deleteHunterBackup(" \t ").ok,
                "ctrl-prof-ep-trim: deleteHunterBackup rejects blank");
    pp::require(!ctrl.copyHunterBackup(" \t ", "snap2").ok &&
                    !ctrl.copyHunterBackup("snap1", " \t ").ok,
                "ctrl-prof-ep-trim: copyHunterBackup rejects blank args");
    pp::require(!ctrl.renameHunterBackup(" \t ", "snap2").ok &&
                    !ctrl.renameHunterBackup("snap1", " \t ").ok,
                "ctrl-prof-ep-trim: renameHunterBackup rejects blank args");

    // Episode marker helpers trim hunterName and token.
    pp::require(ctrl.saveHunterEpisodeMarker("  Rex  ", 1, 2, "  ABCDE  ").ok &&
                    ctrl.lastStatusMessage() == "Saved episode marker Rex:12=ABCDE",
                "ctrl-prof-ep-trim: saveHunterEpisodeMarker trims hunter and token");
    const auto markers = ctrl.listHunterEpisodeMarkers(" \tRex ");
    pp::require(markers.size() == 1 && markers[0] == "ep12.dat",
                "ctrl-prof-ep-trim: listHunterEpisodeMarkers trims hunter");
    const auto marker = ctrl.loadHunterEpisodeMarker("  Rex\t", 1, 2);
    pp::require(marker.has_value() && marker->token == "ABCDE",
                "ctrl-prof-ep-trim: loadHunterEpisodeMarker trims hunter");
    const auto markerVm = ctrl.buildHunterEpisodeMarkersViewModel("  Rex  ");
    pp::require(markerVm.has_value() && markerVm->rows.size() == 1 &&
                    markerVm->rows[0].id == "ep12.dat",
                "ctrl-prof-ep-trim: buildHunterEpisodeMarkersViewModel trims hunter");

    // Profile backup helpers trim hunterName and snapshot names.
    pp::require(ctrl.backupHunter("  Rex  ", "  snap1  ").ok &&
                    ctrl.lastStatusMessage() == "Backed up hunter Rex to snapshot snap1",
                "ctrl-prof-ep-trim: backupHunter trims args");
    const auto bMarkers = ctrl.listHunterBackupEpisodeMarkers("  snap1  ");
    pp::require(bMarkers.size() == 1 && bMarkers[0] == "ep12.dat",
                "ctrl-prof-ep-trim: listHunterBackupEpisodeMarkers trims snapshot");
    const auto bMarker = ctrl.loadHunterBackupEpisodeMarker(" \tsnap1 ", 1, 2);
    pp::require(bMarker.has_value() && bMarker->token == "ABCDE",
                "ctrl-prof-ep-trim: loadHunterBackupEpisodeMarker trims snapshot");
    const auto bMarkerVm = ctrl.buildProfileBackupEpisodeMarkersViewModel("  snap1  ");
    pp::require(bMarkerVm.has_value() && bMarkerVm->rows.size() == 1 &&
                    bMarkerVm->rows[0].id == "ep12.dat",
                "ctrl-prof-ep-trim: buildProfileBackupEpisodeMarkersViewModel trims snapshot");

    pp::require(ctrl.copyHunterBackup("  snap1  ", "  snap2  ").ok &&
                    ctrl.lastStatusMessage() == "Copied profile backup snap1 to snap2",
                "ctrl-prof-ep-trim: copyHunterBackup trims args");
    pp::require(ctrl.renameHunterBackup("  snap2  ", "  snap3  ").ok &&
                    ctrl.lastStatusMessage() == "Renamed profile backup snap2 to snap3",
                "ctrl-prof-ep-trim: renameHunterBackup trims args");

    pp::require(ctrl.deleteHunterEpisodeMarker("  Rex  ", 1, 2).ok &&
                    ctrl.lastStatusMessage() == "Deleted episode marker Rex:12",
                "ctrl-prof-ep-trim: deleteHunterEpisodeMarker trims hunter");
    pp::require(ctrl.saveHunterEpisodeMarker("Rex", 2, 1, "FGHIJ").ok,
                "ctrl-prof-ep-trim: saveHunterEpisodeMarker ep21");
    pp::require(ctrl.clearHunterEpisodeMarkers("  Rex  ").ok &&
                    ctrl.lastStatusMessage() == "Cleared 1 episode marker(s) for Rex",
                "ctrl-prof-ep-trim: clearHunterEpisodeMarkers trims hunter");

    pp::require(ctrl.restoreHunterBackup("  snap3  ", "  Rex  ").ok &&
                    ctrl.lastStatusMessage() == "Restored backup snap3 to hunter Rex",
                "ctrl-prof-ep-trim: restoreHunterBackup trims args");
    pp::require(ctrl.listHunterEpisodeMarkers("Rex").size() == 1 &&
                    ctrl.listHunterEpisodeMarkers("Rex")[0] == "ep12.dat",
                "ctrl-prof-ep-trim: restoreHunterBackup restored ep12.dat");

    pp::require(ctrl.deleteHunterBackup("  snap3  ").ok &&
                    ctrl.lastStatusMessage() == "Deleted profile backup snap3",
                "ctrl-prof-ep-trim: deleteHunterBackup trims snapshot");
    pp::require(ctrl.deleteHunterBackup("snap1").ok,
                "ctrl-prof-ep-trim: cleanup snap1");

    std::filesystem::remove_all(tempRoot, ec);
}

void testMenuControllerRemainingInputTrimming() {
    using namespace pp::profile;
    using namespace pp::ui;

    const std::filesystem::path tempRoot =
        std::filesystem::temp_directory_path() / "pp_menus_saves_ctrl_remaining_trim";
    std::error_code ec;
    std::filesystem::remove_all(tempRoot, ec);
    std::filesystem::create_directories(tempRoot);

    SandboxRoot root = SandboxRoot::fromPath(tempRoot);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    DinopediaCatalog dinopedia = DinopediaCatalog::buildFromSss(
        "object Allosaurus\n"
        "{\n"
        "  set name \"Allosaurus\"\n"
        "  set weight 2500\n"
        "}\n");
    MenuController ctrl(store, catalog, &dinopedia);

    // Create hunter, add trophies, and save a backup snapshot.
    pp::require(ctrl.createHunter("  HunterA  ", true).ok &&
                    ctrl.flow().activeProfile().has_value() &&
                    ctrl.flow().activeProfile()->name == "HunterA" &&
                    ctrl.lastStatusMessage() == "Created hunter HunterA",
                "ctrl-rem-trim: createHunter trims hunterName");
    {
        auto& active = *ctrl.flow().activeProfile();
        TrophyRecord t1;
        t1.species = "Allosaurus";
        t1.sex = "male";
        t1.weight = 1200;
        TrophyRecord t2;
        t2.species = "Allosaurus";
        t2.sex = "female";
        t2.weight = 800;
        active.trophies.push_back(t1);
        active.trophies.push_back(t2);
        pp::require(ctrl.saveActiveHunter().ok, "ctrl-rem-trim: saveActiveHunter");
    }
    pp::require(ctrl.backupHunter("HunterA", "snapA").ok, "ctrl-rem-trim: backupHunter");

    // Trophy room inspection & species helpers trim all inputs.
    const auto activeGallery = TrophyRoomGallery::build(ctrl.flow().activeProfile()->trophies);
    const std::string actor0 = activeGallery.signs()[0].actorName;
    const std::string actor1 = activeGallery.signs()[1].actorName;
    pp::require(!ctrl.inspectHunterTrophyActor(" \t ", actor0).has_value() &&
                    !ctrl.inspectHunterTrophyActor("HunterA", " \t ").has_value() &&
                    ctrl.inspectHunterTrophyActor("  HunterA  ", "  " + actor0 + "  ").has_value(),
                "ctrl-rem-trim: inspectHunterTrophyActor trims args");
    pp::require(!ctrl.inspectProfileBackupTrophyActor(" \t ", actor0).has_value() &&
                    !ctrl.inspectProfileBackupTrophyActor("snapA", " \t ").has_value() &&
                    ctrl.inspectProfileBackupTrophyActor("  snapA  ", "  " + actor0 + "  ").has_value(),
                "ctrl-rem-trim: inspectProfileBackupTrophyActor trims args");
    pp::require(!ctrl.heaviestActiveTrophyForSpecies(" \t ").has_value() &&
                    ctrl.heaviestActiveTrophyForSpecies("  Allosaurus  ").has_value() &&
                    ctrl.heaviestActiveTrophyForSpecies("  Allosaurus  ")->actorName == actor0,
                "ctrl-rem-trim: heaviestActiveTrophyForSpecies trims species");
    pp::require(!ctrl.heaviestHunterTrophyForSpecies(" \t ", "Allosaurus").has_value() &&
                    !ctrl.heaviestHunterTrophyForSpecies("HunterA", " \t ").has_value() &&
                    ctrl.heaviestHunterTrophyForSpecies("  HunterA  ", "  Allosaurus  ").has_value(),
                "ctrl-rem-trim: heaviestHunterTrophyForSpecies trims args");
    pp::require(!ctrl.heaviestProfileBackupTrophyForSpecies(" \t ", "Allosaurus").has_value() &&
                    !ctrl.heaviestProfileBackupTrophyForSpecies("snapA", " \t ").has_value() &&
                    ctrl.heaviestProfileBackupTrophyForSpecies("  snapA  ", "  Allosaurus  ").has_value(),
                "ctrl-rem-trim: heaviestProfileBackupTrophyForSpecies trims args");
    pp::require(!ctrl.lightestActiveTrophyForSpecies(" \t ").has_value() &&
                    ctrl.lightestActiveTrophyForSpecies("  Allosaurus  ").has_value() &&
                    ctrl.lightestActiveTrophyForSpecies("  Allosaurus  ")->actorName == actor1,
                "ctrl-rem-trim: lightestActiveTrophyForSpecies trims species");
    pp::require(!ctrl.lightestHunterTrophyForSpecies(" \t ", "Allosaurus").has_value() &&
                    !ctrl.lightestHunterTrophyForSpecies("HunterA", " \t ").has_value() &&
                    ctrl.lightestHunterTrophyForSpecies("  HunterA  ", "  Allosaurus  ").has_value(),
                "ctrl-rem-trim: lightestHunterTrophyForSpecies trims args");
    pp::require(!ctrl.lightestProfileBackupTrophyForSpecies(" \t ", "Allosaurus").has_value() &&
                    !ctrl.lightestProfileBackupTrophyForSpecies("snapA", " \t ").has_value() &&
                    ctrl.lightestProfileBackupTrophyForSpecies("  snapA  ", "  Allosaurus  ").has_value(),
                "ctrl-rem-trim: lightestProfileBackupTrophyForSpecies trims args");

    // Dinopedia lookup trims species name.
    pp::require(ctrl.inspectDinopediaSpecies(" \t ") == nullptr &&
                    ctrl.inspectDinopediaSpecies("  Allosaurus  ") != nullptr,
                "ctrl-rem-trim: inspectDinopediaSpecies trims speciesName");

    // Profile selection, copy, rename, summary/state loaders, and delete request trim names.
    pp::require(ctrl.selectHunter(" \tHunterA\t").ok &&
                    ctrl.lastStatusMessage() == "Selected hunter HunterA",
                "ctrl-rem-trim: selectHunter trims hunterName");
    pp::require(ctrl.loadProfileSummary("  HunterA  ").has_value() &&
                    ctrl.loadProfileState("  HunterA  ").has_value() &&
                    ctrl.loadProfileBackupSummary("  snapA  ").has_value() &&
                    ctrl.loadProfileBackupState("  snapA  ").has_value(),
                "ctrl-rem-trim: profile summary/state loaders trim names");
    pp::require(!ctrl.loadProfileSummary(" \t ").has_value() &&
                    !ctrl.loadProfileState(" \t ").has_value() &&
                    !ctrl.loadProfileBackupSummary(" \t ").has_value() &&
                    !ctrl.loadProfileBackupState(" \t ").has_value(),
                "ctrl-rem-trim: profile summary/state loaders reject blank names");
    pp::require(ctrl.copyHunter("  HunterA  ", "  HunterB  ").ok &&
                    ctrl.lastStatusMessage() == "Copied hunter HunterA to HunterB" &&
                    store.profileExists("HunterB"),
                "ctrl-rem-trim: copyHunter trims args");
    pp::require(ctrl.renameHunter("  HunterB  ", "  HunterC  ").ok &&
                    ctrl.lastStatusMessage() == "Renamed hunter HunterB to HunterC" &&
                    store.profileExists("HunterC"),
                "ctrl-rem-trim: renameHunter trims args");
    pp::require(!ctrl.requestDeleteHunter(" \t ").ok &&
                    ctrl.requestDeleteHunter("  HunterC  ").ok &&
                    ctrl.pendingDeleteHunter() == "HunterC",
                "ctrl-rem-trim: requestDeleteHunter trims name and rejects whitespace-only");
    ctrl.cancelDeleteHunter();

    // Setting, bind, and layout lookup helpers trim keys/targets/modes/screenRefs.
    pp::require(ctrl.setSetting("cl_fov", "95").ok &&
                    ctrl.hasSettingKey("  cl_fov  ") &&
                    !ctrl.hasSettingKey(" \t "),
                "ctrl-rem-trim: hasSettingKey trims key");
    pp::require(ctrl.setControlBind("SPACE", "+jump", "+alt").ok &&
                    ctrl.bindForKey("  SPACE  ").has_value() &&
                    ctrl.hasSecondaryControlBind("  SPACE  ") &&
                    !ctrl.bindForKey(" \t ").has_value() &&
                    !ctrl.hasSecondaryControlBind(" \t "),
                "ctrl-rem-trim: bindForKey and hasSecondaryControlBind trim key");
    pp::require(ctrl.setLayoutDirective("s", "screen:mainmenu", "mainmenu.scr").ok &&
                    ctrl.layoutForTarget("  screen:mainmenu  ").has_value() &&
                    ctrl.hasLayoutTarget("  screen:mainmenu  ") &&
                    ctrl.layoutTargetsForMode("  s  ").size() == 1u &&
                    ctrl.layoutTargetsForScreenRef("  mainmenu.scr  ").size() == 1u &&
                    ctrl.isScreenRefUsed("  mainmenu.scr  ") &&
                    ctrl.countLayoutsForScreenRef("  mainmenu.scr  ") == 1u &&
                    ctrl.countLayoutsForMode("  s  ") == 1u &&
                    !ctrl.layoutForTarget(" \t ").has_value() &&
                    !ctrl.hasLayoutTarget(" \t ") &&
                    ctrl.layoutTargetsForMode(" \t ").empty() &&
                    ctrl.layoutTargetsForScreenRef(" \t ").empty() &&
                    !ctrl.isScreenRefUsed(" \t ") &&
                    ctrl.countLayoutsForScreenRef(" \t ") == 0u &&
                    ctrl.countLayoutsForMode(" \t ") == 0u,
                "ctrl-rem-trim: layout lookup helpers trim inputs");

    std::filesystem::remove_all(tempRoot, ec);
}

void testSandboxBindHelperTrimming() {
    using namespace pp::profile;

    pp::SaveScript script;
    upsertBindRecord(script, "SPACE", "+jump", "+alt", true);
    upsertBindRecord(script, "W", "+forward", "", true);

    // Blank / whitespace-only guards return false / 0 without mutating.
    pp::require(!hasBindKey(script, " \t\r\n "), "bind-trim: hasBindKey rejects blank");
    pp::require(!hasSecondaryBind(script, " \t "), "bind-trim: hasSecondaryBind rejects blank");
    pp::require(!setSecondaryBind(script, " \t ", "+x"), "bind-trim: setSecondaryBind rejects blank");
    pp::require(!promoteSecondaryBind(script, " \t "), "bind-trim: promoteSecondaryBind rejects blank");
    pp::require(!clearSecondaryBind(script, " \t "), "bind-trim: clearSecondaryBind rejects blank");
    pp::require(replaceBindCommand(script, " \t ", "+x") == 0u,
                "bind-trim: replaceBindCommand returns 0 for blank oldCommand");

    // Leading/trailing ASCII whitespace is trimmed on lookups and mutators.
    pp::require(hasBindKey(script, "  SPACE  "), "bind-trim: hasBindKey trims key");
    pp::require(hasSecondaryBind(script, "\tSPACE\r\n"), "bind-trim: hasSecondaryBind trims key");
    pp::require(!hasSecondaryBind(script, "  W  "), "bind-trim: hasSecondaryBind false when empty");

    pp::require(setSecondaryBind(script, "  W  ", "+sprint"),
                "bind-trim: setSecondaryBind trims key");
    pp::require(getLastBindRecord(script, "W")->secondaryCommand == "+sprint",
                "bind-trim: setSecondaryBind updated W");

    pp::require(promoteSecondaryBind(script, "  W  "),
                "bind-trim: promoteSecondaryBind trims key");
    const auto wAfterPromote = getLastBindRecord(script, "W");
    pp::require(wAfterPromote.has_value() &&
                    wAfterPromote->primaryCommand == "+sprint" &&
                    wAfterPromote->secondaryCommand.empty(),
                "bind-trim: promoteSecondaryBind promoted secondary");

    pp::require(clearSecondaryBind(script, "  SPACE  "),
                "bind-trim: clearSecondaryBind trims key");
    pp::require(getLastBindRecord(script, "SPACE")->secondaryCommand.empty(),
                "bind-trim: clearSecondaryBind cleared secondary");

    // replaceBindCommand trims both oldCommand and newCommand and rejects whitespace-only newCommand.
    expectThrow([&] { (void)replaceBindCommand(script, "+jump", " \t "); },
                "bind-trim: replaceBindCommand rejects whitespace-only newCommand");
    pp::require(replaceBindCommand(script, "  +jump  ", "  +hop  ") == 1u &&
                    getLastBindRecord(script, "SPACE")->primaryCommand == "+hop",
                "bind-trim: replaceBindCommand trims old and new commands");
    pp::require(replaceBindCommand(script, "  +hop  ", "+hop") == 0u,
                "bind-trim: replaceBindCommand no-ops when trimmed commands match");
}

void testSandboxLayoutMutatorTrimming() {
    using namespace pp::profile;

    pp::SaveScript script;
    upsertLayoutRecord(script, "s", "panel_a", "screens.scr:a");
    upsertLayoutRecord(script, "h", "panel_b", "screens.scr:b");

    // Blank / whitespace-only guards still throw.
    expectThrow([&] { (void)setLayoutMode(script, " \t ", "h"); },
                "layout-mut-trim: setLayoutMode rejects blank target");
    expectThrow([&] { (void)setLayoutMode(script, "panel_a", " \t "); },
                "layout-mut-trim: setLayoutMode rejects blank mode");
    expectThrow([&] { (void)setLayoutScreenRef(script, " \t ", "screens.scr:x"); },
                "layout-mut-trim: setLayoutScreenRef rejects blank target");
    expectThrow([&] { (void)setLayoutScreenRef(script, "panel_a", " \t "); },
                "layout-mut-trim: setLayoutScreenRef rejects blank screenRef");
    expectThrow([&] { (void)copyLayoutRecord(script, " \t ", "panel_c"); },
                "layout-mut-trim: copyLayoutRecord rejects blank source");
    expectThrow([&] { (void)copyLayoutRecord(script, "panel_a", " \t "); },
                "layout-mut-trim: copyLayoutRecord rejects blank dest");
    expectThrow([&] { (void)remapLayoutTarget(script, " \t ", "panel_c"); },
                "layout-mut-trim: remapLayoutTarget rejects blank oldTarget");
    expectThrow([&] { (void)remapLayoutTarget(script, "panel_a", " \t "); },
                "layout-mut-trim: remapLayoutTarget rejects blank newTarget");
    expectThrow([&] { (void)swapLayoutTargets(script, " \t ", "panel_b"); },
                "layout-mut-trim: swapLayoutTargets rejects blank targetA");
    expectThrow([&] { (void)swapLayoutTargets(script, "panel_a", " \t "); },
                "layout-mut-trim: swapLayoutTargets rejects blank targetB");
    expectThrow([&] { (void)replaceLayoutScreenRef(script, " \t ", "screens.scr:x"); },
                "layout-mut-trim: replaceLayoutScreenRef rejects blank old");
    expectThrow([&] { (void)replaceLayoutScreenRef(script, "screens.scr:a", " \t "); },
                "layout-mut-trim: replaceLayoutScreenRef rejects blank new");
    expectThrow([&] { (void)replaceLayoutMode(script, " \t ", "h"); },
                "layout-mut-trim: replaceLayoutMode rejects blank old");
    expectThrow([&] { (void)replaceLayoutMode(script, "s", " \t "); },
                "layout-mut-trim: replaceLayoutMode rejects blank new");
    expectThrow([&] { (void)toggleLayoutMode(script, " \t "); },
                "layout-mut-trim: toggleLayoutMode rejects blank target");

    // Leading/trailing ASCII whitespace is trimmed before token validation.
    pp::require(setLayoutMode(script, "  panel_a  ", "  h  ") &&
                    getLastLayoutRecord(script, "panel_a")->mode == "h",
                "layout-mut-trim: setLayoutMode trims args");
    pp::require(setLayoutScreenRef(script, "  panel_a  ", "  screens.scr:a2  ") &&
                    getLastLayoutRecord(script, "panel_a")->screenRef == "screens.scr:a2",
                "layout-mut-trim: setLayoutScreenRef trims args");
    pp::require(copyLayoutRecord(script, "  panel_a  ", "  panel_c  ") &&
                    getLastLayoutRecord(script, "panel_c")->screenRef == "screens.scr:a2",
                "layout-mut-trim: copyLayoutRecord trims args");
    pp::require(remapLayoutTarget(script, "  panel_c  ", "  panel_d  ") &&
                    !getLastLayoutRecord(script, "panel_c").has_value() &&
                    getLastLayoutRecord(script, "panel_d")->screenRef == "screens.scr:a2",
                "layout-mut-trim: remapLayoutTarget trims args");
    pp::require(swapLayoutTargets(script, "  panel_a  ", "  panel_b  ") &&
                    getLastLayoutRecord(script, "panel_a")->screenRef == "screens.scr:b" &&
                    getLastLayoutRecord(script, "panel_b")->screenRef == "screens.scr:a2",
                "layout-mut-trim: swapLayoutTargets trims args");
    pp::require(replaceLayoutScreenRef(script, "  screens.scr:b  ", "  screens.scr:b2  ") == 1u &&
                    getLastLayoutRecord(script, "panel_a")->screenRef == "screens.scr:b2",
                "layout-mut-trim: replaceLayoutScreenRef trims args");
    pp::require(replaceLayoutMode(script, "  h  ", "  s  ") == 3u &&
                    getLastLayoutRecord(script, "panel_a")->mode == "s",
                "layout-mut-trim: replaceLayoutMode trims args");
    pp::require(toggleLayoutMode(script, "  panel_a  ") &&
                    getLastLayoutRecord(script, "panel_a")->mode == "h",
                "layout-mut-trim: toggleLayoutMode trims target");
}

void testSandboxNonLayoutMutatorTrimming() {
    using namespace pp::profile;

    auto expectThrow = [](auto&& fn, const char* msg) {
        bool threw = false;
        try {
            fn();
        } catch (const std::exception&) {
            threw = true;
        }
        pp::require(threw, msg);
    };

    pp::SaveScript script;

    // 1) Blank/whitespace-only arguments still throw.
    expectThrow([&] { upsertSetRecord(script, "   ", "val"); },
                "mut-trim: upsertSetRecord rejects blank key");
    expectThrow([&] { upsertSetInt(script, "\t\n", 1); },
                "mut-trim: upsertSetInt rejects blank key");
    expectThrow([&] { copySetRecord(script, "   ", "dst"); },
                "mut-trim: copySetRecord rejects blank srcKey");
    expectThrow([&] { copySetRecord(script, "src", "  "); },
                "mut-trim: copySetRecord rejects blank dstKey");
    expectThrow([&] { renameSetRecord(script, "   ", "dst"); },
                "mut-trim: renameSetRecord rejects blank oldKey");
    expectThrow([&] { renameSetRecord(script, "src", "\t"); },
                "mut-trim: renameSetRecord rejects blank newKey");
    expectThrow([&] { swapSetRecords(script, "   ", "b"); },
                "mut-trim: swapSetRecords rejects blank keyA");
    expectThrow([&] { swapSetRecords(script, "a", "  "); },
                "mut-trim: swapSetRecords rejects blank keyB");
    expectThrow([&] { toggleSetBool(script, " \t "); },
                "mut-trim: toggleSetBool rejects blank key");
    expectThrow([&] { upsertBindRecord(script, "   ", "+fire"); },
                "mut-trim: upsertBindRecord rejects blank key");
    expectThrow([&] { remapBindKey(script, "   ", "f"); },
                "mut-trim: remapBindKey rejects blank oldKey");
    expectThrow([&] { remapBindKey(script, "e", "  "); },
                "mut-trim: remapBindKey rejects blank newKey");
    expectThrow([&] { copyBindKey(script, "   ", "f"); },
                "mut-trim: copyBindKey rejects blank srcKey");
    expectThrow([&] { copyBindKey(script, "e", "\t"); },
                "mut-trim: copyBindKey rejects blank dstKey");
    expectThrow([&] { swapBindKeys(script, "   ", "f"); },
                "mut-trim: swapBindKeys rejects blank keyA");
    expectThrow([&] { swapBindKeys(script, "e", "  "); },
                "mut-trim: swapBindKeys rejects blank keyB");
    expectThrow([&] { upsertLayoutRecord(script, "  ", "panel_a", "a.scr"); },
                "mut-trim: upsertLayoutRecord rejects blank mode");
    expectThrow([&] { upsertLayoutRecord(script, "s", "  ", "a.scr"); },
                "mut-trim: upsertLayoutRecord rejects blank target");
    expectThrow([&] { upsertLayoutRecord(script, "s", "panel_a", "  "); },
                "mut-trim: upsertLayoutRecord rejects blank screenRef");

    // 2) Set mutators trim ASCII whitespace and store trimmed keys.
    upsertSetRecord(script, "  player_name  ", "Alice");
    pp::require(getLastSetValue(script, "player_name") == "Alice",
                "mut-trim: upsertSetRecord trims key");
    upsertSetInt(script, "\tcl_fov\t", 95);
    pp::require(getLastSetInt(script, "cl_fov") == 95,
                "mut-trim: upsertSetInt trims key");
    pp::require(copySetRecord(script, "  cl_fov ", "  cl_fov_copy  ") &&
                    getLastSetInt(script, "cl_fov_copy") == 95,
                "mut-trim: copySetRecord trims args");
    pp::require(renameSetRecord(script, "  cl_fov_copy ", "\tcl_fov_alt ") &&
                    !getLastSetValue(script, "cl_fov_copy").has_value() &&
                    getLastSetInt(script, "cl_fov_alt") == 95,
                "mut-trim: renameSetRecord trims args");
    pp::require(swapSetRecords(script, "  player_name ", "  cl_fov_alt  ") &&
                    getLastSetInt(script, "player_name") == 95 &&
                    getLastSetValue(script, "cl_fov_alt") == "Alice",
                "mut-trim: swapSetRecords trims args");
    pp::require(toggleSetBool(script, "  cl_hud  ") &&
                    getLastSetInt(script, "cl_hud") == 1,
                "mut-trim: toggleSetBool trims key and enables");
    pp::require(!toggleSetBool(script, "\tcl_hud\n") &&
                    getLastSetInt(script, "cl_hud") == 0,
                "mut-trim: toggleSetBool trims key and disables");

    // 3) Bind mutators trim ASCII whitespace and store trimmed keys.
    upsertBindRecord(script, "  space  ", "+jump", "+use");
    pp::require(getLastBindRecord(script, "space").has_value() &&
                    getLastBindRecord(script, "space")->primaryCommand == "+jump",
                "mut-trim: upsertBindRecord trims key");
    pp::require(copyBindKey(script, "  space ", "  e  ") &&
                    getLastBindRecord(script, "e")->primaryCommand == "+jump",
                "mut-trim: copyBindKey trims args");
    pp::require(remapBindKey(script, "  e ", "\tf ") &&
                    !getLastBindRecord(script, "e").has_value() &&
                    getLastBindRecord(script, "f")->primaryCommand == "+jump",
                "mut-trim: remapBindKey trims args");
    upsertBindRecord(script, "g", "+fire");
    pp::require(swapBindKeys(script, "  f ", "  g  ") &&
                    getLastBindRecord(script, "f")->primaryCommand == "+fire" &&
                    getLastBindRecord(script, "g")->primaryCommand == "+jump",
                "mut-trim: swapBindKeys trims args");

    // 4) upsertLayoutRecord trims mode, target, and screenRef.
    upsertLayoutRecord(script, "  s  ", "\tscreen:mainmenu ", "  mainmenu.scr  ");
    const auto layout = getLastLayoutRecord(script, "screen:mainmenu");
    pp::require(layout.has_value() &&
                    layout->mode == "s" &&
                    layout->target == "screen:mainmenu" &&
                    layout->screenRef == "mainmenu.scr",
                "mut-trim: upsertLayoutRecord trims mode/target/screenRef");
}

void testLoadoutIdDeduplication() {
    using pp::ui::CareerCatalog;
    using pp::ui::CareerFlow;
    using pp::ui::CareerSessionBridge;
    using pp::ui::ContractEntry;
    using pp::ui::HuntBriefingData;
    using pp::ui::HunterProfileState;

    CareerFlow flow;
    HunterProfileState profile;
    profile.name = "DedupHunter";
    profile.ownedWeapons = {"Rifle", "Trank"};
    profile.ownedEquipment = {"CoverScent", "Compass"};
    profile.equippedWeaponId = "  Rifle  ";
    profile.equippedWeaponIds = {" Rifle ", "Trank", "Rifle", "   ", "\tTrank\t"};
    profile.equippedEquipmentIds = {"CoverScent", "Compass"};
    const auto selRes = flow.selectProfile(profile);
    pp::require(selRes.ok, "dedup: selectProfile should succeed");
    pp::require(flow.activeProfile().has_value(), "dedup: activeProfile missing");
    pp::require(flow.activeProfile()->equippedWeaponId == "Rifle",
                "dedup: equippedWeaponId should be trimmed");
    pp::require(flow.activeProfile()->equippedWeaponIds.size() == 2u &&
                    flow.activeProfile()->equippedWeaponIds[0] == "Rifle" &&
                    flow.activeProfile()->equippedWeaponIds[1] == "Trank",
                "dedup: selectProfile should trim and deduplicate equippedWeaponIds");

    CareerCatalog catalog;
    pp::ui::ContractEntry contract;
    contract.objectName = "Mission11";
    contract.displayName = "Test Hunt";
    contract.mapName = "Zone1";
    catalog.contracts.push_back(contract);
    pp::require(flow.transitionTo(pp::ui::ScreenId::ContractSelect).ok,
                "dedup: transitionTo ContractSelect failed");
    pp::require(flow.selectContract(catalog, "Mission11").ok, "dedup: selectContract failed");
    // Simulate a caller mutating activeProfile()->equippedWeaponIds directly with duplicates.
    flow.activeProfile()->equippedWeaponIds = {" Rifle ", "Rifle", " Trank ", "Trank"};
    pp::require(flow.enterHuntBriefing().ok, "dedup: enterHuntBriefing failed");
    const auto& brief = *flow.currentBriefing();
    pp::require(brief.equippedWeaponIds.size() == 2u &&
                    brief.equippedWeaponIds[0] == "Rifle" &&
                    brief.equippedWeaponIds[1] == "Trank",
                "dedup: enterHuntBriefing should trim and deduplicate equippedWeaponIds");

    HuntBriefingData rawBrief;
    rawBrief.hunterName = "DedupHunter";
    rawBrief.contractObjectName = "Mission11";
    rawBrief.mapName = "Zone1";
    rawBrief.equippedWeaponId = " Rifle ";
    rawBrief.equippedWeaponIds = {"Rifle", " Rifle ", "Trank", " ", "Trank"};
    rawBrief.equippedEquipmentIds = {" CoverScent ", "CoverScent", "Compass", "\t", " Compass"};
    const auto desc = CareerSessionBridge::buildDescriptor(rawBrief);
    pp::require(desc.isValid(), "dedup: HuntLaunchDescriptor should be valid");
    pp::require(desc.equippedWeaponIds.size() == 2u &&
                    desc.equippedWeaponIds[0] == "Rifle" &&
                    desc.equippedWeaponIds[1] == "Trank",
                "dedup: buildDescriptor should trim and deduplicate equippedWeaponIds");
    pp::require(desc.equippedEquipmentIds.size() == 2u &&
                    desc.equippedEquipmentIds[0] == "CoverScent" &&
                    desc.equippedEquipmentIds[1] == "Compass",
                "dedup: buildDescriptor should trim and deduplicate equippedEquipmentIds");
}

void testLoadoutSlotNormalizationAndDispatch() {
    using pp::profile::SandboxProfileStore;
    using pp::profile::SandboxRoot;
    using pp::ui::CareerCatalog;
    using pp::ui::CareerFlow;
    using pp::ui::HunterProfileState;
    using pp::ui::MenuController;
    using pp::ui::ScreenFlowTrace;
    using pp::ui::StoreItem;

    // 1) CareerFlow::equipWeaponSlot normalizes padded/duplicate slots before cap check & unequip.
    CareerFlow flow;
    HunterProfileState profile;
    profile.name = "SlotHunter";
    profile.ownedWeapons = {"Rifle", "Trank"};
    pp::require(flow.selectProfile(profile).ok, "slot-norm: selectProfile failed");
    flow.activeProfile()->equippedWeaponId = " Rifle ";
    flow.activeProfile()->equippedWeaponIds = {"Rifle", " Rifle ", "   "};
    pp::require(flow.equipWeaponSlot(" Trank ", true).ok,
                "slot-norm: padded duplicate should not consume second slot");
    pp::require(flow.activeProfile()->equippedWeaponIds.size() == 2u &&
                    flow.activeProfile()->equippedWeaponIds[0] == "Rifle" &&
                    flow.activeProfile()->equippedWeaponIds[1] == "Trank" &&
                    flow.activeProfile()->equippedWeaponId == "Rifle",
                "slot-norm: equippedWeaponIds normalized after equipWeaponSlot");
    flow.activeProfile()->equippedWeaponIds = {" Rifle ", "Rifle", " Trank "};
    pp::require(flow.equipWeaponSlot("Rifle", false).ok, "slot-norm: unequip Rifle failed");
    pp::require(flow.activeProfile()->equippedWeaponIds.size() == 1u &&
                    flow.activeProfile()->equippedWeaponIds[0] == "Trank" &&
                    flow.activeProfile()->equippedWeaponId == "Trank",
                "slot-norm: unequip removes all padded duplicates and promotes remaining slot");

    // 2) CareerFlow::equipWeapon normalizes padded/duplicate slots before swapping.
    flow.activeProfile()->equippedWeaponIds = {" Trank ", "Rifle", "Trank", "   "};
    pp::require(flow.equipWeapon(" Rifle ").ok, "slot-norm: equipWeapon failed");
    pp::require(flow.activeProfile()->equippedWeaponIds.size() == 2u &&
                    flow.activeProfile()->equippedWeaponIds[0] == "Rifle" &&
                    flow.activeProfile()->equippedWeaponIds[1] == "Trank" &&
                    flow.activeProfile()->equippedWeaponId == "Rifle",
                "slot-norm: equipWeapon normalizes and swaps primary slot");

    // 3) MenuController loadout mutators trim payloads and canonicalize purchase auto-equip id.
    const auto tempRoot = std::filesystem::temp_directory_path() / "pp_ms_loadout_dispatch_norm";
    {
        std::error_code ec;
        std::filesystem::remove_all(tempRoot, ec);
        std::filesystem::create_directories(tempRoot, ec);
    }
    struct Cleanup {
        std::filesystem::path dir;
        ~Cleanup() {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
        }
    } cleanup{tempRoot};

    SandboxRoot root = SandboxRoot::fromPath(tempRoot.string());
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    StoreItem weapon;
    weapon.kind = StoreItem::Kind::Weapon;
    weapon.id = "TrankProj";
    weapon.displayName = "Tranq";
    weapon.price = 100;
    weapon.baseEpisode = 1;
    weapon.subEpisode = 1;
    catalog.weapons.push_back(weapon);

    StoreItem equip;
    equip.kind = StoreItem::Kind::Equipment;
    equip.id = "CoverScent";
    equip.displayName = "Cover Scent";
    equip.price = 50;
    equip.baseEpisode = 1;
    equip.subEpisode = 1;
    catalog.equipment.push_back(equip);

    pp::ui::ContractEntry contract;
    contract.objectName = "E1M1_Hunt";
    contract.displayName = "Episode 1 Mission 1";
    contract.mapName = "Zone1";
    contract.requiredBaseEpisode = 1;
    contract.requiredSubEpisode = 1;
    catalog.contracts.push_back(contract);

    ScreenFlowTrace trace;
    MenuController ctrl(store, catalog);
    ctrl.setFlowTrace(&trace);
    pp::require(ctrl.createHunter("DispatchHunter").ok, "slot-norm: createHunter failed");

    trace.clear();
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Weapon, " trankproj ", true).ok,
                "slot-norm: lowercase padded purchaseItemAndSave failed");
    pp::require(ctrl.flow().activeProfile()->isWeaponEquipped("TrankProj"),
                "slot-norm: purchaseItemAndSave auto-equips canonical id");
    pp::require(ctrl.lastStatusMessage() == "Purchased TrankProj",
                "slot-norm: purchaseItemAndSave uses canonical trimmed status");
    pp::require(!trace.entries().empty() && trace.entries().back().payload == "TrankProj",
                "slot-norm: purchaseItemAndSave uses canonical trimmed trace payload");

    trace.clear();
    pp::require(ctrl.equipWeaponAndSave(" trankproj ").ok,
                "slot-norm: lowercase padded equipWeaponAndSave failed");
    pp::require(ctrl.lastStatusMessage() == "Equipped weapon TrankProj" &&
                    !trace.entries().empty() && trace.entries().back().payload == "TrankProj",
                "slot-norm: equipWeaponAndSave canonicalizes status and trace payload");

    trace.clear();
    pp::require(ctrl.equipWeaponSlotAndSave(" trankproj ", false).ok,
                "slot-norm: lowercase padded equipWeaponSlotAndSave unequip failed");
    pp::require(ctrl.lastStatusMessage() == "Unequipped weapon TrankProj" &&
                    !trace.entries().empty() && trace.entries().back().payload == "TrankProj",
                "slot-norm: equipWeaponSlotAndSave canonicalizes unequip status and trace payload");

    trace.clear();
    pp::require(ctrl.equipWeaponSlotAndSave(" trankproj ", true).ok,
                "slot-norm: lowercase padded equipWeaponSlotAndSave equip failed");
    pp::require(ctrl.flow().activeProfile()->isWeaponEquipped("TrankProj") &&
                    ctrl.lastStatusMessage() == "Equipped weapon TrankProj" &&
                    !trace.entries().empty() && trace.entries().back().payload == "TrankProj",
                "slot-norm: equipWeaponSlotAndSave canonicalizes equip status and trace payload");

    trace.clear();
    pp::require(ctrl.purchaseItemAndSave(StoreItem::Kind::Equipment, " coverscent ", true).ok,
                "slot-norm: lowercase padded equipment purchaseItemAndSave failed");
    pp::require(ctrl.flow().activeProfile()->equippedEquipmentIds.count("CoverScent") == 1u,
                "slot-norm: equipment purchaseItemAndSave auto-equips canonical id");
    pp::require(ctrl.lastStatusMessage() == "Purchased CoverScent" &&
                    !trace.entries().empty() && trace.entries().back().payload == "CoverScent",
                "slot-norm: equipment purchaseItemAndSave uses canonical trimmed status/trace");

    trace.clear();
    pp::require(ctrl.equipEquipmentAndSave(" coverscent ", false).ok,
                "slot-norm: lowercase padded equipEquipmentAndSave unequip failed");
    pp::require(ctrl.lastStatusMessage() == "Unequipped CoverScent" &&
                    !trace.entries().empty() && trace.entries().back().payload == "CoverScent",
                "slot-norm: equipEquipmentAndSave canonicalizes unequip status and trace payload");

    trace.clear();
    pp::require(ctrl.equipEquipmentAndSave(" coverscent ", true).ok,
                "slot-norm: lowercase padded equipEquipmentAndSave equip failed");
    pp::require(ctrl.flow().activeProfile()->equippedEquipmentIds.count("CoverScent") == 1u &&
                    ctrl.lastStatusMessage() == "Equipped CoverScent" &&
                    !trace.entries().empty() && trace.entries().back().payload == "CoverScent",
                "slot-norm: equipEquipmentAndSave canonicalizes equip status and trace payload");

    trace.clear();
    pp::require(ctrl.selectContract(" e1m1_hunt ").ok,
                "slot-norm: lowercase padded selectContract failed");
    pp::require(ctrl.lastStatusMessage() == "Selected contract E1M1_Hunt" &&
                    !trace.entries().empty() && trace.entries().back().payload == "E1M1_Hunt",
                "slot-norm: selectContract canonicalizes status and trace payload");

    trace.clear();
    pp::require(ctrl.saveLastMission(" e1m1_hunt ").ok,
                "slot-norm: saveLastMission failed");
    pp::require(ctrl.selectLastMission().ok,
                "slot-norm: selectLastMission failed");
    pp::require(ctrl.lastStatusMessage() == "Selected last mission E1M1_Hunt" &&
                    !trace.entries().empty() && trace.entries().back().payload == "E1M1_Hunt",
                "slot-norm: selectLastMission canonicalizes status and trace payload");
}

void testScreenModelsProfileBriefingAndLayoutDiffParity() {
    using namespace pp::ui;

    // 1. buildProfileSelectView skips whitespace-only entries, trims ids/titles,
    //    and reports the rendered row count in "Profiles: N".
    const ScreenViewModel profVm = buildProfileSelectView(
        {"   ", "  Alex \t", "\r\n", " Casey "}, "Alex", "Casey");
    pp::require(profVm.rows.size() == 2u,
                "screen-parity: buildProfileSelectView skips blank profile names");
    pp::require(profVm.summaryLines.size() >= 2u &&
                    profVm.summaryLines[0] == "Last hunter: Casey" &&
                    profVm.summaryLines[1] == "Profiles: 2",
                "screen-parity: buildProfileSelectView counts non-blank rows");
    const ScreenRow* alexRow = profVm.findRow("Alex");
    const ScreenRow* caseyRow = profVm.findRow("Casey");
    pp::require(alexRow != nullptr && alexRow->title == "Alex" &&
                    alexRow->selected && alexRow->badge == "Active",
                "screen-parity: buildProfileSelectView trims active row id and title");
    pp::require(caseyRow != nullptr && caseyRow->title == "Casey" &&
                    !caseyRow->selected && caseyRow->badge == "Last",
                "screen-parity: buildProfileSelectView trims last row id and title");

    // 2. buildHuntBriefingView trims equippedEquipmentIds and skips blank entries.
    CareerCatalog cat;
    ContractEntry c;
    c.objectName = "Mission11";
    c.displayName = "First Hunt";
    c.mapName = "zone01";
    cat.contracts.push_back(c);

    CareerFlow flow;
    HunterProfileState p;
    p.name = "Alex";
    p.ownedWeapons.insert("Rifle");
    p.equippedWeaponId = "Rifle";
    p.equippedEquipmentIds = {"   ", "  CoverScent \t", "\n"};
    pp::require(flow.selectProfile(p).ok, "screen-parity: selectProfile failed");
    pp::require(flow.transitionTo(ScreenId::ContractSelect).ok,
                "screen-parity: transition to ContractSelect failed");
    flow.activeProfile()->equippedEquipmentIds = {"   ", "  CoverScent \t", "\n"};
    pp::require(flow.selectContract(cat, "Mission11").ok, "screen-parity: selectContract failed");
    pp::require(flow.enterHuntBriefing().ok, "screen-parity: enterHuntBriefing failed");
    // Also force whitespace directly on briefing's vector to verify view-layer guard.
    // (CareerFlow::enterHuntBriefing already trims, so this exercises both layers.)
    const ScreenViewModel briefVm = buildHuntBriefingView(flow);
    pp::require(briefVm.rows.size() == 2u &&
                    briefVm.findRow("weapon") != nullptr &&
                    briefVm.findRow("CoverScent") != nullptr,
                "screen-parity: buildHuntBriefingView trims/skips blank equipment ids");

    // 3. buildLayoutsDiffView falls back to findAuthenticLayoutByScreenRef
    //    matching buildLayoutsView when target is custom.
    LayoutDiffEntry addedByRef;
    addedByRef.target = "custom_credits_panel";
    addedByRef.otherLayout = ActiveLayoutDirective{"s", "custom_credits_panel", "screens.scr:credits"};
    LayoutDiffEntry removedByRef;
    removedByRef.target = "custom_dino_panel";
    removedByRef.baseLayout = ActiveLayoutDirective{"h", "custom_dino_panel", "screens.scr:dinopedia"};
    const ScreenViewModel diffVm = buildLayoutsDiffView({addedByRef, removedByRef});
    const ScreenRow* addedRow = diffVm.findRow("custom_credits_panel");
    const ScreenRow* removedRow = diffVm.findRow("custom_dino_panel");
    pp::require(addedRow != nullptr && addedRow->selected && addedRow->tooltip == "Credits",
                "screen-parity: buildLayoutsDiffView falls back to otherLayout screenRef");
    pp::require(removedRow != nullptr && removedRow->selected && removedRow->tooltip == "Dinopedia",
                "screen-parity: buildLayoutsDiffView falls back to baseLayout screenRef");
}

static void testScreenModelsIdTrimAndDiffFormatParity() {
    using namespace pp::ui;

    // 1. buildContractSelectView, buildLoadoutStoreView, and buildDinopediaView trim row ids
    //    so ScreenViewModel::findRow matches trimmed queries even with padded inputs.
    CareerCatalog cat;
    ContractEntry c;
    c.objectName = "  Mission11 \t";
    c.displayName = " First Hunt ";
    c.requiredBaseEpisode = 1;
    c.requiredSubEpisode = 1;
    cat.contracts.push_back(c);

    StoreItem w;
    w.kind = StoreItem::Kind::Weapon;
    w.id = "  Rifle \t";
    w.displayName = "   ";
    cat.weapons.push_back(w);

    CareerFlow flow;
    HunterProfileState p;
    p.name = "Alex";
    p.credits = 500;
    pp::require(flow.selectProfile(p).ok, "screen-id-trim: selectProfile");

    const ScreenViewModel contractVm = buildContractSelectView(flow, cat, false);
    pp::require(contractVm.rows.size() == 1u && contractVm.findRow("Mission11") != nullptr,
                "screen-id-trim: buildContractSelectView trims row id");

    const ScreenViewModel loadoutVm = buildLoadoutStoreView(flow, cat);
    const ScreenRow* rifleRow = loadoutVm.findRow("Rifle");
    pp::require(rifleRow != nullptr && rifleRow->title == "Rifle",
                "screen-id-trim: buildLoadoutStoreView trims row id and fallback title");

    // 2. buildControlsDiffView omits dangling " / " when primaryCommand is blank.
    ControlBindDiffEntry bindDiff;
    bindDiff.key = "  f \t";
    bindDiff.otherBind = ActiveControlBind{"f", "   ", "  reload  "};
    const ScreenViewModel bindDiffVm = buildControlsDiffView({bindDiff});
    const ScreenRow* bindRow = bindDiffVm.findRow("f");
    pp::require(bindRow != nullptr &&
                    bindRow->value == "reload" &&
                    bindRow->subtitle == "<unbound> -> reload",
                "screen-diff-fmt: buildControlsDiffView omits dangling slash");

    // 3. buildLayoutsDiffView omits dangling space and falls back to baseLayout screenRef on Changed.
    LayoutDiffEntry layoutDiff;
    layoutDiff.target = "  custom_panel  ";
    layoutDiff.baseLayout = ActiveLayoutDirective{"s", "custom_panel", "screens.scr:credits"};
    layoutDiff.otherLayout = ActiveLayoutDirective{"  ", "custom_panel", "  custom.scr  "};
    const ScreenViewModel layoutDiffVm = buildLayoutsDiffView({layoutDiff});
    const ScreenRow* layoutRow = layoutDiffVm.findRow("custom_panel");
    pp::require(layoutRow != nullptr &&
                    layoutRow->value == "custom.scr" &&
                    layoutRow->subtitle == "s screens.scr:credits -> custom.scr" &&
                    layoutRow->selected &&
                    layoutRow->tooltip == "Credits",
                "screen-diff-fmt: buildLayoutsDiffView omits dangling space and falls back to baseLayout screenRef");
}

static void testScreenModelsControlDiffAndStoreLockReasonParity() {
    using namespace pp::ui;

    // 1. buildLoadoutStoreView uses trimmed item id in unaffordable lockReason.
    CareerCatalog cat;
    StoreItem w;
    w.kind = StoreItem::Kind::Weapon;
    w.id = "  HeavyRifle \t";
    w.displayName = "Heavy Rifle";
    w.price = 1000;
    w.baseEpisode = 1;
    w.subEpisode = 1;
    cat.weapons.push_back(w);

    CareerFlow flow;
    HunterProfileState p;
    p.name = "Alex";
    p.credits = 100;
    pp::require(flow.selectProfile(p).ok, "ctrl-diff-parity: selectProfile");

    const ScreenViewModel loadoutVm = buildLoadoutStoreView(flow, cat);
    const ScreenRow* row = loadoutVm.findRow("HeavyRifle");
    pp::require(row != nullptr && row->locked &&
                    row->lockReason == "HeavyRifle will cost 1000 Credits.",
                "ctrl-diff-parity: buildLoadoutStoreView trims item id in lockReason");

    // 2. buildControlsDiffView resolves secondaryCommand label on Added/Removed/Changed
    //    and falls back to baseBind label on Changed when otherBind has no authentic label.
    ControlBindDiffEntry addedSecondary;
    addedSecondary.key = "r";
    addedSecondary.otherBind = ActiveControlBind{"r", "  custom_cmd  ", "  reload  "};

    ControlBindDiffEntry removedSecondary;
    removedSecondary.key = "c";
    removedSecondary.baseBind = ActiveControlBind{"c", "   ", "  crouch  "};

    ControlBindDiffEntry changedFallback;
    changedFallback.key = "b";
    changedFallback.baseBind = ActiveControlBind{"b", "usebinoculars", ""};
    changedFallback.otherBind = ActiveControlBind{"b", "custom_binoc", ""};

    const ScreenViewModel diffVm =
        buildControlsDiffView({addedSecondary, removedSecondary, changedFallback});
    const ScreenRow* rRow = diffVm.findRow("r");
    pp::require(rRow != nullptr && rRow->selected && rRow->tooltip == "Reload Weapon",
                "ctrl-diff-parity: Added falls back to secondaryCommand label");
    const ScreenRow* cRow = diffVm.findRow("c");
    pp::require(cRow != nullptr && cRow->selected && cRow->tooltip == "Crouch",
                "ctrl-diff-parity: Removed falls back to secondaryCommand label");
    const ScreenRow* bRow = diffVm.findRow("b");
    pp::require(bRow != nullptr && bRow->selected && bRow->tooltip == "Binoculars",
                "ctrl-diff-parity: Changed falls back to baseBind label");
}

void testScreenModelsBlankBindsAndNulloptDiffParity() {
    using namespace pp::ui;

    // 1. buildControlsView with only whitespace-key binds leaves subtitles empty
    //    and omits the "Active key binds:" summary line.
    const std::vector<ActiveControlBind> blankBinds = {
        {"   ", "reload", ""},
        {"\t", "crouch", ""},
    };
    const ScreenViewModel controlsVm = buildControlsView(blankBinds);
    pp::require(controlsVm.summaryLines.size() == 1u &&
                    controlsVm.summaryLines[0] == "Bindings: " +
                                                      std::to_string(kDefaultControlBindings.size()),
                "blank-binds-parity: summary omits Active key binds when all keys blank");
    const ScreenRow* reloadRow = controlsVm.findRow("reload");
    pp::require(reloadRow != nullptr && reloadRow->subtitle.empty() && !reloadRow->selected,
                "blank-binds-parity: reload row leaves subtitle empty when no active binds");
    pp::require(controlsVm.findAction("clear_binds") == nullptr,
                "blank-binds-parity: clear_binds action omitted when no active binds");

    // 2. buildCvarsDiffView, buildControlsDiffView, buildLayoutsDiffView, and
    //    buildConfigDiffSummaryView skip entries where both base and other are nullopt.
    CvarDiffEntry emptyCvar;
    emptyCvar.key = "cl_fov";
    CvarDiffEntry addedCvar;
    addedCvar.key = "cl_hud";
    addedCvar.otherValue = "1";
    const ScreenViewModel cvarDiffVm = buildCvarsDiffView({emptyCvar, addedCvar});
    pp::require(cvarDiffVm.rows.size() == 1u && cvarDiffVm.findRow("cl_fov") == nullptr &&
                    cvarDiffVm.findRow("cl_hud") != nullptr,
                "nullopt-diff-parity: cvars diff skips both-nullopt entry");

    ControlBindDiffEntry emptyBind;
    emptyBind.key = "r";
    ControlBindDiffEntry removedBind;
    removedBind.key = "c";
    removedBind.baseBind = ActiveControlBind{"c", "crouch", ""};
    const ScreenViewModel bindDiffVm = buildControlsDiffView({emptyBind, removedBind});
    pp::require(bindDiffVm.rows.size() == 1u && bindDiffVm.findRow("r") == nullptr &&
                    bindDiffVm.findRow("c") != nullptr,
                "nullopt-diff-parity: controls diff skips both-nullopt entry");

    LayoutDiffEntry emptyLayout;
    emptyLayout.target = "screen:mainmenu";
    LayoutDiffEntry addedLayout;
    addedLayout.target = "screen:credit_screen";
    addedLayout.otherLayout = ActiveLayoutDirective{"s", "screen:credit_screen", "screens.scr:credits"};
    const ScreenViewModel layoutDiffVm = buildLayoutsDiffView({emptyLayout, addedLayout});
    pp::require(layoutDiffVm.rows.size() == 1u &&
                    layoutDiffVm.findRow("screen:mainmenu") == nullptr &&
                    layoutDiffVm.findRow("screen:credit_screen") != nullptr,
                "nullopt-diff-parity: layouts diff skips both-nullopt entry");

    const ScreenViewModel summaryVm = buildConfigDiffSummaryView(
        {emptyCvar, addedCvar}, {emptyBind, removedBind}, {emptyLayout, addedLayout});
    pp::require(summaryVm.rows.size() == 3u &&
                    summaryVm.summaryLines[0] == "Total: 3" &&
                    summaryVm.summaryLines[1] == "Settings: 1, Binds: 1, Layouts: 1",
                "nullopt-diff-parity: summary diff excludes all both-nullopt entries");
}

void testScreenModelsBlankBindAndLayoutDiffs() {
    using namespace pp::ui;

    ControlBindDiffEntry bothBlankBind;
    bothBlankBind.key = "space";
    bothBlankBind.baseBind = ActiveControlBind{"space", "   ", ""};
    bothBlankBind.otherBind = ActiveControlBind{"space", "", "\t"};

    ControlBindDiffEntry changedToBlankBind;
    changedToBlankBind.key = "r";
    changedToBlankBind.baseBind = ActiveControlBind{"r", "reload", ""};
    changedToBlankBind.otherBind = ActiveControlBind{"r", "   ", ""};

    ControlBindDiffEntry changedFromBlankBind;
    changedFromBlankBind.key = "c";
    changedFromBlankBind.baseBind = ActiveControlBind{"c", "", " "};
    changedFromBlankBind.otherBind = ActiveControlBind{"c", "crouch", ""};

    const ScreenViewModel bindVm =
        buildControlsDiffView({bothBlankBind, changedToBlankBind, changedFromBlankBind});
    pp::require(bindVm.rows.size() == 2u && bindVm.findRow("space") == nullptr,
                "blank-diff: controls diff skips both-blank bind entry");
    const ScreenRow* rRow = bindVm.findRow("r");
    const ScreenRow* cRow = bindVm.findRow("c");
    pp::require(rRow != nullptr && rRow->subtitle == "reload -> <unbound>" &&
                    rRow->tooltip == "Reload Weapon",
                "blank-diff: controls diff renders <unbound> for blank otherBind");
    pp::require(cRow != nullptr && cRow->subtitle == "<unbound> -> crouch" &&
                    cRow->tooltip == "Crouch",
                "blank-diff: controls diff renders <unbound> for blank baseBind");

    LayoutDiffEntry bothBlankLayout;
    bothBlankLayout.target = "screen:blank";
    bothBlankLayout.baseLayout = ActiveLayoutDirective{"   ", "screen:blank", ""};
    bothBlankLayout.otherLayout = ActiveLayoutDirective{"", "screen:blank", "  "};

    LayoutDiffEntry changedToBlankLayout;
    changedToBlankLayout.target = "screen:mainmenu";
    changedToBlankLayout.baseLayout =
        ActiveLayoutDirective{"s", "screen:mainmenu", "mainmenu.scr"};
    changedToBlankLayout.otherLayout =
        ActiveLayoutDirective{" ", "screen:mainmenu", "  "};

    LayoutDiffEntry changedFromBlankLayout;
    changedFromBlankLayout.target = "screen:credit_screen";
    changedFromBlankLayout.baseLayout =
        ActiveLayoutDirective{"", "screen:credit_screen", "   "};
    changedFromBlankLayout.otherLayout =
        ActiveLayoutDirective{"s", "screen:credit_screen", "screens.scr:credits"};

    const ScreenViewModel layoutVm =
        buildLayoutsDiffView({bothBlankLayout, changedToBlankLayout, changedFromBlankLayout});
    pp::require(layoutVm.rows.size() == 2u && layoutVm.findRow("screen:blank") == nullptr,
                "blank-diff: layouts diff skips both-blank layout entry");
    const ScreenRow* mainRow = layoutVm.findRow("screen:mainmenu");
    const ScreenRow* credRow = layoutVm.findRow("screen:credit_screen");
    pp::require(mainRow != nullptr && mainRow->subtitle == "s mainmenu.scr -> <unset>",
                "blank-diff: layouts diff renders <unset> for blank otherLayout");
    pp::require(credRow != nullptr && credRow->subtitle == "<unset> -> s screens.scr:credits",
                "blank-diff: layouts diff renders <unset> for blank baseLayout");

    const ScreenViewModel summaryVm = buildConfigDiffSummaryView(
        {},
        {bothBlankBind, changedToBlankBind, changedFromBlankBind},
        {bothBlankLayout, changedToBlankLayout, changedFromBlankLayout});
    pp::require(summaryVm.rows.size() == 4u &&
                    summaryVm.summaryLines[0] == "Total: 4" &&
                    summaryVm.summaryLines[1] == "Settings: 0, Binds: 2, Layouts: 2",
                "blank-diff: summary diff counts exclude both-blank binds and layouts");
}

void testScreenModelsBlankCvarDiffs() {
    using namespace pp::ui;

    CvarDiffEntry bothBlankCvar{"last_hunter", std::string("   "), std::string("\t")};
    CvarDiffEntry nulloptAndBlankCvar{"last_mission", std::nullopt, std::string("  ")};
    CvarDiffEntry changedToBlankCvar{"cl_fov", std::string(" 90 "), std::string("   ")};
    CvarDiffEntry changedFromBlankCvar{"cl_hud", std::string(""), std::string(" 1 ")};
    CvarDiffEntry addedTrimmedCvar{"custom_add", std::nullopt, std::string("  foo  ")};
    CvarDiffEntry removedTrimmedCvar{"custom_rem", std::string("  bar  "), std::nullopt};

    const ScreenViewModel vm = buildCvarsDiffView({
        bothBlankCvar,
        nulloptAndBlankCvar,
        changedToBlankCvar,
        changedFromBlankCvar,
        addedTrimmedCvar,
        removedTrimmedCvar,
    });
    pp::require(vm.rows.size() == 4u &&
                    vm.findRow("last_hunter") == nullptr &&
                    vm.findRow("last_mission") == nullptr,
                "blank-cvar-diff: skips both-blank and nullopt+blank entries");

    const ScreenRow* fovRow = vm.findRow("cl_fov");
    const ScreenRow* hudRow = vm.findRow("cl_hud");
    const ScreenRow* addRow = vm.findRow("custom_add");
    const ScreenRow* remRow = vm.findRow("custom_rem");
    pp::require(fovRow != nullptr && fovRow->subtitle == "90 -> <unset>" &&
                    fovRow->value.empty(),
                "blank-cvar-diff: renders <unset> and trims value for blank otherValue");
    pp::require(hudRow != nullptr && hudRow->subtitle == "<unset> -> 1" &&
                    hudRow->value == "1",
                "blank-cvar-diff: renders <unset> and trims value for blank baseValue");
    pp::require(addRow != nullptr && addRow->subtitle == "<unset> -> foo" &&
                    addRow->value == "foo",
                "blank-cvar-diff: trims Added value");
    pp::require(remRow != nullptr && remRow->subtitle == "bar -> <unset>" &&
                    remRow->value == "bar",
                "blank-cvar-diff: trims Removed value");

    const ScreenViewModel summaryVm = buildConfigDiffSummaryView(
        {bothBlankCvar, nulloptAndBlankCvar, changedToBlankCvar, changedFromBlankCvar},
        {},
        {});
    pp::require(summaryVm.rows.size() == 2u &&
                    summaryVm.summaryLines[0] == "Total: 2" &&
                    summaryVm.summaryLines[1] == "Settings: 2, Binds: 0, Layouts: 0",
                "blank-cvar-diff: summary diff excludes both-blank cvar entries");
}

void testScreenModelsLayoutModeLabelAndCvarValueTrim() {
    using namespace pp::ui;

    pp::require(formatLayoutModeLabel("") == "Mode: <unset>",
                "formatLayoutModeLabel('') returns 'Mode: <unset>'");
    pp::require(formatLayoutModeLabel("  \t ") == "Mode: <unset>",
                "formatLayoutModeLabel whitespace returns 'Mode: <unset>'");
    pp::require(formatLayoutModeLabel("custom") == "Mode: custom",
                "formatLayoutModeLabel preserves custom mode");

    const ScreenViewModel layoutsVm = buildLayoutsView({
        {"  ", "screen:mainmenu", "mainmenu.scr"},
        {"s", "screen:credit_screen", "screens.scr:credits"},
    });
    const ScreenRow* mainRow = layoutsVm.findRow("screen:mainmenu");
    pp::require(mainRow != nullptr && mainRow->badge.empty() &&
                    mainRow->subtitle == "Mode: <unset>",
                "buildLayoutsView labels blank mode as 'Mode: <unset>'");

    const ScreenViewModel cvarsVm = buildCvarsView({
        {"  cl_fov  ", "  90\t "},
        {"custom_blank", "   \t  "},
    });
    const ScreenRow* fovRow = cvarsVm.findRow("cl_fov");
    const ScreenRow* blankRow = cvarsVm.findRow("custom_blank");
    pp::require(fovRow != nullptr && fovRow->value == "90",
                "buildCvarsView trims setting value");
    pp::require(blankRow != nullptr && blankRow->value.empty(),
                "buildCvarsView trims whitespace-only setting value to empty");
}

void testScreenModelsBlankCommandControlBinds() {
    using namespace pp::ui;

    const ScreenViewModel ghostOnlyVm = buildControlsView({
        {"SPACE", "", "   "},
        {"\t", "attack", ""},
    });
    pp::require(ghostOnlyVm.summaryLines.size() == 1u &&
                    ghostOnlyVm.summaryLines[0] ==
                        "Bindings: " + std::to_string(kDefaultControlBindings.size()),
                "buildControlsView ignores blank-command binds in summary");
    pp::require(ghostOnlyVm.findAction("clear_binds") == nullptr,
                "buildControlsView omits clear_binds when only blank-command binds exist");
    for (const auto& row : ghostOnlyVm.rows) {
        pp::require(row.subtitle.empty() && !row.selected,
                    "buildControlsView leaves default rows unset when only blank-command binds exist");
    }

    const ScreenViewModel mixedVm = buildControlsView({
        {"SPACE", "  ", "\t"},
        {"R", std::string(kControlReloadCmd), ""},
    });
    pp::require(mixedVm.summaryLines.size() == 2u &&
                    mixedVm.summaryLines[1] == "Active key binds: 1",
                "buildControlsView counts only binds with a non-blank command");
    const ScreenRow* reloadRow = mixedVm.findRow(kControlReloadCmd);
    pp::require(reloadRow != nullptr && reloadRow->selected &&
                    reloadRow->subtitle == "Bound: R",
                "buildControlsView binds valid command alongside blank-command bind");
    pp::require(mixedVm.findAction("clear_binds") != nullptr,
                "buildControlsView shows clear_binds when a real bind exists");
}

void testScreenModelsControlBindKeyDeduplication() {
    using namespace pp::ui;

    const ScreenViewModel vm = buildControlsView({
        {"R", std::string(kControlReloadCmd), std::string(kControlReloadCmd)},
        {" R ", std::string(kControlReloadCmd), ""},
        {"F", "custom_cmd", "custom_cmd"},
        {"F1", "custom_cmd", ""},
        {" F ", "custom_cmd", ""},
    });

    const ScreenRow* reloadRow = vm.findRow(kControlReloadCmd);
    pp::require(reloadRow != nullptr && reloadRow->selected &&
                    reloadRow->subtitle == "Bound: R",
                "buildControlsView deduplicates repeated default command keys after trimming");

    const ScreenRow* customRow = vm.findRow("custom_cmd");
    pp::require(customRow != nullptr && customRow->selected &&
                    customRow->subtitle == "Custom bind: F, F1",
                "buildControlsView deduplicates custom command keys without substring collisions");
}

void testScreenModelsNoOpTrimmedDiffs() {
    using namespace pp::ui;

    const ScreenViewModel cvarVm = buildCvarsDiffView({
        {"cl_fov", std::string(" 75 "), std::string("75")},
        {"cl_hud", std::string(" 1 "), std::string("0")},
    });
    pp::require(cvarVm.rows.size() == 1u && cvarVm.rows[0].id == "cl_hud" &&
                    cvarVm.rows[0].badge == "Changed" &&
                    cvarVm.rows[0].subtitle == "1 -> 0",
                "buildCvarsDiffView skips equal-after-trim no-op entries");

    const ScreenViewModel bindVm = buildControlsDiffView({
        {"R", ActiveControlBind{"R", " reload ", " "},
         ActiveControlBind{"R", "reload", ""}},
        {"F", ActiveControlBind{"F", " use ", ""},
         ActiveControlBind{"F", " ", "use"}},
        {"G", ActiveControlBind{"G", "cmd_a", ""},
         ActiveControlBind{"G", "cmd_b", ""}},
    });
    pp::require(bindVm.rows.size() == 1u && bindVm.rows[0].id == "G" &&
                    bindVm.rows[0].badge == "Changed" &&
                    bindVm.rows[0].subtitle == "cmd_a -> cmd_b",
                "buildControlsDiffView skips equal-after-format no-op entries");

    const ScreenViewModel layoutVm = buildLayoutsDiffView({
        {"screen:mainmenu", ActiveLayoutDirective{" s ", "screen:mainmenu", " mainmenu.scr "},
         ActiveLayoutDirective{"s", "screen:mainmenu", "mainmenu.scr"}},
        {"hud", ActiveLayoutDirective{"s", "hud", "screens.scr:hudtime"},
         ActiveLayoutDirective{"h", "hud", "screens.scr:hudtime"}},
    });
    pp::require(layoutVm.rows.size() == 1u && layoutVm.rows[0].id == "hud" &&
                    layoutVm.rows[0].badge == "Changed" &&
                    layoutVm.rows[0].subtitle == "s screens.scr:hudtime -> h screens.scr:hudtime",
                "buildLayoutsDiffView skips equal-after-format no-op entries");

    const ScreenViewModel summaryVm = buildConfigDiffSummaryView(
        {
            {"cl_fov", std::string(" 75 "), std::string("75")},
            {"cl_hud", std::string("1"), std::string("0")},
        },
        {
            {"R", ActiveControlBind{"R", " reload ", ""},
             ActiveControlBind{"R", "reload", ""}},
        },
        {
            {"screen:mainmenu", ActiveLayoutDirective{" s ", "screen:mainmenu", "mainmenu.scr"},
             ActiveLayoutDirective{"s", "screen:mainmenu", " mainmenu.scr "}},
        });
    pp::require(summaryVm.rows.size() == 1u && summaryVm.rows[0].id == "set:cl_hud",
                "buildConfigDiffSummaryView omits no-op trimmed diffs across all sections");
}

void testTrophySignPreviewAssetKeys() {
    using namespace pp::ui;

    pp::require(trophySignAssetKey("Velociraptor") == "ssm:trophy_sign_velociraptor",
                "trophySignAssetKey lowercases species");
    pp::require(trophySignAssetKey("  T-Rex  ") == "ssm:trophy_sign_t-rex",
                "trophySignAssetKey trims surrounding whitespace");
    pp::require(trophySignAssetKey("") == "ssm:trophy_sign_unknown" &&
                    trophySignAssetKey("   \t ") == "ssm:trophy_sign_unknown",
                "trophySignAssetKey falls back to unknown for blank species");

    // Trophy Room view model propagates authentic ssm:trophy_sign_<species> previewAssetKey.
    TrophyRecord named;
    named.species = "  Triceratops  ";
    named.sex = "male";
    named.weight = 1400;
    named.missionName = "M2";
    TrophyRecord blank;
    blank.species = "   ";
    blank.sex = "female";
    blank.weight = 200;
    const auto gallery = TrophyRoomGallery::build({named, blank});
    const auto trophyVm = buildTrophyRoomView(gallery, TrophySortOrder::SlotIndex);
    pp::require(trophyVm.rows.size() == 2u, "trophy-preview: row count");
    pp::require(trophyVm.rows[0].previewAssetKey == "ssm:trophy_sign_triceratops",
                "trophy-preview: named trophy previewAssetKey matches sign key");
    pp::require(trophyVm.rows[1].previewAssetKey == "ssm:trophy_sign_unknown",
                "trophy-preview: blank species falls back to unknown sign key");

    // Post-hunt summary trophy row also populates previewAssetKey.
    CareerCatalog catalog;
    ContractEntry c;
    c.objectName = "e1_m1";
    c.displayName = "Hunt One";
    c.mapName = "ZoneA";
    c.rewardCredits = 100;
    catalog.contracts.push_back(c);

    CareerFlow flow;
    HunterProfileState hunter;
    hunter.name = "Alex";
    hunter.ownedWeapons.insert("rifle_1");
    hunter.equippedWeaponId = "rifle_1";
    pp::require(flow.selectProfile(hunter).ok, "trophy-preview: selectProfile");
    pp::require(flow.transitionTo(ScreenId::ContractSelect).ok, "trophy-preview: ContractSelect");
    pp::require(flow.selectContract(catalog, "e1_m1", false).ok, "trophy-preview: selectContract");
    pp::require(flow.enterHuntBriefing().ok, "trophy-preview: enterHuntBriefing");
    pp::require(flow.transitionTo(ScreenId::Loading).ok, "trophy-preview: Loading");
    pp::require(flow.transitionTo(ScreenId::InHunt).ok, "trophy-preview: InHunt");
    PostHuntOutcome outcome;
    outcome.succeeded = true;
    outcome.missionObjectName = "e1_m1";
    outcome.prizeMoney = 100;
    outcome.trophy = TrophyRecord{"  Velociraptor ", "male", 350, "ZoneA", "e1_m1"};
    pp::require(flow.finishHunt(outcome).ok, "trophy-preview: finishHunt");
    const auto postVm = buildPostHuntSummaryView(flow);
    pp::require(postVm.rows.size() == 1u &&
                    postVm.rows[0].previewAssetKey == "ssm:trophy_sign_velociraptor",
                "trophy-preview: post-hunt summary trophy row carries sign previewAssetKey");
}

void testScreenModelsProfileDedupAndBriefingParity() {
    using namespace pp::ui;

    // 1) buildProfileSelectView deduplicates trimmed profile names preserving first-seen order.
    const auto profVm = buildProfileSelectView(
        {"  Alice ", "Bob", "Alice", "   ", " Bob  ", "Cara"}, "Alice", "Bob");
    pp::require(profVm.rows.size() == 3u &&
                    profVm.rows[0].id == "Alice" && profVm.rows[0].badge == "Active" &&
                    profVm.rows[1].id == "Bob" && profVm.rows[1].badge == "Last" &&
                    profVm.rows[2].id == "Cara" && profVm.rows[2].badge.empty(),
                "profile-dedup: duplicate trimmed profile names deduplicated in order");
    pp::require(profVm.summaryLines.back() == "Profiles: 3",
                "profile-dedup: summary count reflects deduplicated rows");

    // 2) buildHuntBriefingView omits blank Hunter line and deduplicates weapons/equipment.
    CareerCatalog catalog;
    ContractEntry c;
    c.objectName = "e1_m1";
    c.displayName = "Briefing Parity";
    c.mapName = "ZoneA";
    c.rewardCredits = 250;
    catalog.contracts.push_back(c);

    CareerFlow flow;
    HunterProfileState hunter;
    hunter.name = "Sam";
    hunter.ownedWeapons = {"rifle_1", "shotgun_1"};
    hunter.ownedEquipment = {"call_1", "binoc_1"};
    hunter.equippedWeaponId = "rifle_1";
    hunter.equippedWeaponIds = {"rifle_1", "shotgun_1"};
    hunter.equippedEquipmentIds = {"call_1", "binoc_1"};
    pp::require(flow.selectProfile(hunter).ok, "briefing-parity: selectProfile");
    pp::require(flow.transitionTo(ScreenId::ContractSelect).ok, "briefing-parity: ContractSelect");
    pp::require(flow.selectContract(catalog, "e1_m1", false).ok, "briefing-parity: selectContract");
    pp::require(flow.enterHuntBriefing().ok, "briefing-parity: enterHuntBriefing");

    // Simulate blank hunter name and duplicate/whitespace loadout entries in the briefing snapshot.
    auto& mutBriefing = const_cast<std::optional<HuntBriefingData>&>(flow.currentBriefing());
    pp::require(mutBriefing.has_value(), "briefing-parity: has briefing");
    mutBriefing->hunterName = "   ";
    mutBriefing->equippedWeaponIds = {" rifle_1 ", "shotgun_1", "  shotgun_1 ", "   "};
    mutBriefing->equippedEquipmentIds = {" call_1 ", "call_1", "binoc_1", "  "};

    const auto briefVm = buildHuntBriefingView(flow);
    for (const auto& line : briefVm.summaryLines) {
        pp::require(line.rfind("Hunter:", 0) != 0,
                    "briefing-parity: blank hunter name omitted from summaryLines");
    }
    pp::require(briefVm.rows.size() == 4u &&
                    briefVm.rows[0].id == "weapon" && briefVm.rows[0].title == "rifle_1" &&
                    briefVm.rows[1].id == "shotgun_1" && briefVm.rows[1].subtitle == "Secondary Weapon" &&
                    briefVm.rows[2].id == "call_1" && briefVm.rows[2].subtitle == "Equipment" &&
                    briefVm.rows[3].id == "binoc_1" && briefVm.rows[3].subtitle == "Equipment",
                "briefing-parity: duplicate/blank weapon and equipment rows deduplicated");
}

void testScreenModelsBackupDedupAndHunterTrimParity() {
    using namespace pp::ui;

    // 1. buildConfigBackupsView deduplicates trimmed backup names (first-seen order).
    const auto backupVm = buildConfigBackupsView({
        {"pre_hunt", 2u, 1u, 0u, 1u, true, {}},
        {"  pre_hunt  ", 9u, 9u, 9u, 0u, false, "duplicate corrupt"},
        {"   ", 1u, 0u, 0u, 0u, true, {}},
        {"post_hunt", 3u, 0u, 1u, 0u, false, "bad syntax"},
    });
    pp::require(backupVm.rows.size() == 2u &&
                    backupVm.rows[0].id == "pre_hunt" && backupVm.rows[0].badge == "Valid" &&
                    backupVm.rows[1].id == "post_hunt" && backupVm.rows[1].badge == "Corrupt",
                "backup-dedup: trimmed names deduplicated preserving first-seen entry");
    pp::require(backupVm.summaryLines.size() == 2u &&
                    backupVm.summaryLines[0] == "Backups: 2" &&
                    backupVm.summaryLines[1] == "Valid: 1, Corrupt: 1",
                "backup-dedup: summary counts exclude duplicate and blank names");

    // 2. buildMainMenuView and buildContractSelectView trim/omit blank hunter names.
    CareerCatalog cat;
    CareerFlow flow;
    HunterProfileState profile;
    profile.name = "  Alice  ";
    profile.unlockedEpisode = EpisodeRank{2, 1};
    flow.selectProfile(profile);
    auto& mutProfile = const_cast<std::optional<HunterProfileState>&>(flow.activeProfile());
    pp::require(mutProfile.has_value(), "hunter-trim: active profile exists");
    mutProfile->name = "  Alice  ";

    const auto mainTrimVm = buildMainMenuView(flow);
    pp::require(!mainTrimVm.summaryLines.empty() && mainTrimVm.summaryLines[0] == "Hunter: Alice",
                "hunter-trim: MainMenu trims hunter name");
    const auto contractTrimVm = buildContractSelectView(flow, cat);
    pp::require(!contractTrimVm.summaryLines.empty() &&
                    contractTrimVm.summaryLines[0] == "Hunter: Alice (Ep 2.1)",
                "hunter-trim: ContractSelect trims hunter name");

    mutProfile->name = "   ";
    const auto mainBlankVm = buildMainMenuView(flow);
    for (const auto& line : mainBlankVm.summaryLines) {
        pp::require(line.rfind("Hunter:", 0) != 0,
                    "hunter-trim: MainMenu omits blank Hunter line");
    }
    const auto contractBlankVm = buildContractSelectView(flow, cat);
    pp::require(!contractBlankVm.summaryLines.empty() &&
                    contractBlankVm.summaryLines[0] == "Episode: Ep 2.1",
                "hunter-trim: ContractSelect shows Episode line when hunter name is blank");
}

void testScreenModelsLastWinsDeduplication() {
    using namespace pp::ui;

    // 1. buildLayoutsView deduplicates trimmed target with last-wins semantics.
    const ScreenViewModel layoutVm = buildLayoutsView({
        {"s", "screen:mainmenu", "old.scr"},
        {"h", " screen:mainmenu ", "mainmenu.scr"},
        {"s", "   ", "ignored.scr"},
        {"sm", "dialog:entername", "screens.scr:GetHunterName"},
    });
    pp::require(layoutVm.rows.size() == 2u &&
                    layoutVm.rows[0].id == "screen:mainmenu" &&
                    layoutVm.rows[0].badge == "h" &&
                    layoutVm.rows[0].value == "mainmenu.scr" &&
                    layoutVm.rows[1].id == "dialog:entername" &&
                    layoutVm.rows[1].badge == "sm",
                "last-wins-dedup: buildLayoutsView keeps first-seen order with last-wins values");
    pp::require(layoutVm.summaryLines.size() == 2u &&
                    layoutVm.summaryLines[0] == "Active layout directives: 2" &&
                    layoutVm.summaryLines[1] == "Shown: 1, Hidden: 1",
                "last-wins-dedup: buildLayoutsView summary counts match deduplicated rows");

    // 2. buildCvarsView deduplicates trimmed key with last-wins semantics.
    const ScreenViewModel cvarVm = buildCvarsView({
        {"cl_fov", "75"},
        {" cl_fov ", "90"},
        {"   ", "1"},
        {"my_custom", "foo"},
        {"my_custom", "bar"},
    });
    pp::require(cvarVm.rows.size() == 2u &&
                    cvarVm.rows[0].id == "cl_fov" && cvarVm.rows[0].value == "90" &&
                    cvarVm.rows[1].id == "my_custom" && cvarVm.rows[1].value == "bar",
                "last-wins-dedup: buildCvarsView keeps first-seen order with last-wins values");
    pp::require(cvarVm.summaryLines.size() == 2u &&
                    cvarVm.summaryLines[0] == "Active cvars: 2" &&
                    cvarVm.summaryLines[1] == "Verified: 1, Custom: 1",
                "last-wins-dedup: buildCvarsView summary counts match deduplicated rows");

    // 3. Diff views deduplicate trimmed keys/targets with last-wins semantics,
    //    so a later no-op entry overrides an earlier diff.
    const ScreenViewModel cvarDiffVm = buildCvarsDiffView({
        {"cl_hud", std::string("0"), std::string("1")},
        {" cl_hud ", std::string("1"), std::string("1")},
        {"cl_fov", std::nullopt, std::string("80")},
        {"cl_fov", std::nullopt, std::string("95")},
    });
    pp::require(cvarDiffVm.rows.size() == 1u &&
                    cvarDiffVm.rows[0].id == "cl_fov" &&
                    cvarDiffVm.rows[0].badge == "Added" &&
                    cvarDiffVm.rows[0].value == "95",
                "last-wins-dedup: buildCvarsDiffView applies last-wins before emitting rows");
    pp::require(cvarDiffVm.summaryLines.size() == 2u &&
                    cvarDiffVm.summaryLines[0] == "Differences: 1" &&
                    cvarDiffVm.summaryLines[1] == "Added: 1, Removed: 0, Changed: 0",
                "last-wins-dedup: buildCvarsDiffView summary counts deduplicated diffs");

    const ScreenViewModel bindDiffVm = buildControlsDiffView({
        {"f", std::nullopt, ActiveControlBind{"f", "fire", ""}},
        {" f ", ActiveControlBind{"f", "fire", ""}, ActiveControlBind{"f", "fire", ""}},
        {"r", std::nullopt, ActiveControlBind{"r", "reload", ""}},
        {"r", std::nullopt, ActiveControlBind{"r", "weapon_reload", ""}},
    });
    pp::require(bindDiffVm.rows.size() == 1u &&
                    bindDiffVm.rows[0].id == "r" &&
                    bindDiffVm.rows[0].value == "weapon_reload",
                "last-wins-dedup: buildControlsDiffView applies last-wins before emitting rows");

    const ScreenViewModel layoutDiffVm = buildLayoutsDiffView({
        {"hud", std::nullopt, ActiveLayoutDirective{"s", "hud", "a.scr"}},
        {" hud ", ActiveLayoutDirective{"s", "hud", "a.scr"}, ActiveLayoutDirective{"s", "hud", "a.scr"}},
        {"gameinfo", std::nullopt, ActiveLayoutDirective{"s", "gameinfo", "b.scr"}},
        {"gameinfo", std::nullopt, ActiveLayoutDirective{"h", "gameinfo", "c.scr"}},
    });
    pp::require(layoutDiffVm.rows.size() == 1u &&
                    layoutDiffVm.rows[0].id == "gameinfo" &&
                    layoutDiffVm.rows[0].value == "h c.scr",
                "last-wins-dedup: buildLayoutsDiffView applies last-wins before emitting rows");
}

void testMenuControllerTitleAndOwnerTrimming() {
    using namespace pp::profile;
    using namespace pp::ui;

    const auto tmpDir =
        std::filesystem::temp_directory_path() / "pp_menus_mc_owner_trim";
    std::filesystem::remove_all(tmpDir);
    std::filesystem::create_directories(tmpDir);
    const SandboxRoot root = SandboxRoot::fromPath(tmpDir);
    SandboxProfileStore store(root);
    CareerCatalog catalog;
    MenuController controller(store, catalog);

    pp::require(controller.createHunter("Scout").ok,
                "mc-owner-trim: createHunter Scout succeeds");
    SettingsSnapshot snap;
    snap.lastHunter = "  Scout  ";
    controller.saveSettings(snap);

    const ScreenViewModel sumBlank = controller.buildProfileSummariesViewModel("   ");
    pp::require(sumBlank.title == "Hunter Profiles",
                "mc-owner-trim: blank profile summaries title defaults cleanly");
    pp::require(sumBlank.rows.size() == 1u && sumBlank.rows[0].badge == "Active",
                "mc-owner-trim: trimmed active profile badge matches");

    const ScreenViewModel sumTrim = controller.buildProfileSummariesViewModel("  Roster  ");
    pp::require(sumTrim.title == "Roster",
                "mc-owner-trim: profile summaries title is trimmed");

    const ScreenViewModel backupsBlank = controller.buildProfileBackupsViewModel(" \t ");
    pp::require(backupsBlank.title == "Profile Backups",
                "mc-owner-trim: blank profile backups title defaults cleanly");

    const ScreenViewModel backupSumsBlank = controller.buildProfileBackupSummariesViewModel("");
    pp::require(backupSumsBlank.title == "Profile Backup Summaries",
                "mc-owner-trim: blank profile backup summaries title defaults cleanly");

    pp::require(controller.selectHunter("Scout").ok,
                "mc-owner-trim: selectHunter Scout succeeds");
    const auto markerVm = controller.buildActiveProfileEpisodeMarkersViewModel();
    pp::require(markerVm.has_value() &&
                    !markerVm->summaryLines.empty() &&
                    markerVm->summaryLines[0].find("Hunter: Scout") == 0u,
                "mc-owner-trim: active hunter episode markers header includes hunter");
    std::filesystem::remove_all(tmpDir);
}

void testMenuControllerDiffAndConfigSummaryTrimming() {
    using namespace pp::profile;
    using namespace pp::ui;

    ProfileDiff diff;
    diff.baseName = "  Alpha  ";
    diff.otherName = "  Beta ";
    diff.valid = true;
    diff.equal = false;
    diff.equippedWeaponChanged = true;
    diff.baseEquippedWeaponId = "   ";
    diff.otherEquippedWeaponId = "  rifle_1  ";
    diff.addedWeapons = {"", "  ", "  shotgun_1  "};
    const ScreenViewModel diffVm =
        MenuController::formatProfileDiffViewModel(diff, "   ", " \t ");
    pp::require(diffVm.screenKey == "profile_diff",
                "mc-diff-trim: blank screenKey defaults cleanly");
    pp::require(diffVm.title == "Profile Differences",
                "mc-diff-trim: blank title defaults cleanly");
    pp::require(!diffVm.summaryLines.empty() &&
                    diffVm.summaryLines[0] == "Base: Alpha | Other: Beta",
                "mc-diff-trim: base/other names are trimmed");
    pp::require(diffVm.rows.size() == 2u,
                "mc-diff-trim: blank added weapon entries are skipped");
    pp::require(diffVm.rows[0].subtitle == "None -> rifle_1",
                "mc-diff-trim: whitespace weapon id renders as None");
    pp::require(diffVm.rows[1].id == "weapon:shotgun_1" &&
                    diffVm.rows[1].title == "shotgun_1",
                "mc-diff-trim: diff item id and title are trimmed");

    ProfileDiff errDiff;
    errDiff.valid = false;
    errDiff.error = "   ";
    const ScreenViewModel errDiffVm =
        MenuController::formatProfileDiffViewModel(errDiff, "custom_key", "  Title ");
    pp::require(errDiffVm.title == "Title",
                "mc-diff-trim: padded title is trimmed");
    pp::require(errDiffVm.rows.size() == 1u &&
                    errDiffVm.rows[0].subtitle == "Diff failed",
                "mc-diff-trim: blank diff error defaults cleanly");

    ConfigBackupInfo cfgInfo;
    cfgInfo.valid = false;
    cfgInfo.error = "  \t ";
    const ScreenViewModel cfgVm = MenuController::formatConfigSummaryViewModel(
        cfgInfo, " config_backup_summary ", "   ", "   ");
    pp::require(cfgVm.screenKey == "config_backup_summary",
                "mc-cfg-trim: screenKey is trimmed");
    pp::require(cfgVm.title == "Config Backup Summary",
                "mc-cfg-trim: blank backup summary title defaults cleanly");
    pp::require(!cfgVm.summaryLines.empty() && cfgVm.summaryLines[0] == "Status: Corrupt",
                "mc-cfg-trim: blank fileSummaryLine is omitted");
    pp::require(cfgVm.rows.size() == 1u &&
                    cfgVm.rows[0].title == "Corrupt backup" &&
                    cfgVm.rows[0].subtitle == "Invalid config",
                "mc-cfg-trim: blank config error defaults cleanly");
}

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
        testProfileAdapterAndTrophyRoom();
        testDinopediaSynthetic();
        testProgressionTrophySortingAndScreenModels();
        testMenuControllerAndSettings();
        testStoreAssetsAndTrophyRoomController();
        testMenuControllerEdgeCasesAndStoreDiagnostics();
        testDinopediaFilterAndSessionBridge();
        testFlowTraceAndResetFilters();
        testTrophyTieAndInfoCardFormatting();
        testStoreTraceAndScreenEdgeCases();
        testHunterDirectTracingAndSettingsRoundTrip();
        testTrophyExportAndMultiWordSpeciesPersistence();
        testProfileAdapterAndSandboxEdgeCases();
        testCareerFlowAndStoreAssetsEdgeCases();
        testDinopediaAndScreenModelEdgeCases();
        testFlowTraceAndSessionBridgeEdgeCases();
        testSerializeSaveScriptAndKeyValidation();
        testProfileAdapterRoundTripAndSaturation();
        testMenuControllerAllScreensWithoutProfile();
        testStoreAssetAndTrophyExtremeEdgeCases();
        testTrophyAndScreenModelEmptyFieldEdgeCases();
        testCareerAndAdapterWhitespaceEdgeCases();
        testMenuControllerWhitespaceEdgeCases();
        testTrophyAndDinopediaWhitespaceEdgeCases();
        testScreenModelsWhitespaceAndCorruptTrophies();
        testSandboxAndStoreAssetsWhitespaceAndCorruptEp();
        testProfilesStrayEntriesAndEpisodeBasenames();
        testSandboxValidateComponentAndAtomicWrite();
        testSandboxSizeLimitsAndSerializationBounds();
        testTrophyBoundsAdapterAndControllerErrorPaths();
        testControllerPersistenceAndCatalogBoundaries();
        testSessionBridgeAndHostFallbackEdgeCases();
        testLoadingCreditsInHuntAndSettingsViewModels();
        testLastMissionAndPreviewAssetKeys();
        testViewModelAssetKeyWiringAndLastMissionController();
        testLoadoutEquipmentCapEnforcement();
        testMultiWeaponLoadoutSlots();
        testLoadoutStoreDispatchActions();
        testSaveLastMissionDispatchAction();
        testSelectLastMissionAndStoreUiHelpers();
        testAuthenticUiTooltipsAndLabels();
        testRowTooltipsStoreStatsAndLoadLastHunterShortcut();
        testAssetKeysSettingsTipsAndInspectTrophyShortcut();
        testControlLabelsMissionLabelAndInspectSpeciesShortcut();
        testLoaderBackgroundKeysAndControlBindingCommands();
        testControlsViewAndMenuConfigCvars();
        testMenuControllerControlsAndSettingsHelpers();
        testMenuControllerSetSettingIntAndSettingsDispatch();
        testSandboxBindHelpersAndControllerBindings();
        testLayoutRecordHelpersAndGameConfig();
        testMenuControllerLayoutDirectives();
        testLayoutQueriesModeAndScreenRefRemoval();
        testLayoutScreenRefCopyAndModeRemoval();
        testLayoutRemapSwapAndViewModel();
        testLayoutBulkOpsToggleAndModalMode();
        testAuthenticLayoutsCatalogAndControllerActions();
        testSetRecordHelpersAndVerifiedCvarCatalog();
        testSetBulkOpsPrefixQueriesAndCvarsFilter();
        testSetRenameSwapToggleReplaceAndCvarsScope();
        testSetDiffMergeKindFilterAndResetSetting();
        testBindAndLayoutDiffMerge();
        testUnifiedConfigDiffMerge();
        testConfigBackupsAndRestore();
        testConfigBackupManagementAndDispatchActions();
        testProfileCopyRenameAndEpisodeMarkers();
        testProfileSummariesAndEpisodeMarkerCleanup();
        testProfileDiffAndEpisodeMarkerControllerActions();
        testProfileBackupsAndControllerActions();
        testProfileBackupCopyRenameAndDiff();
        testProfileBackupSummariesAndPairDiff();
        testConfigBackupSummariesAndPairDiff();
        testConfigBackupListSummariesAndDefaultsDiff();
        testConfigSummaryAndToggleSettingBoolAction();
        testProfileSummaryLoadersAndActiveSummary();
        testActiveDiffAndBackupLoaders();
        testActiveUnsavedDiffAndLoadConfig();
        testActiveSaveReloadAndBackupActions();
        testActiveHunterManagementActions();
        testEpisodeMarkerSaveAndViewModel();
        testHunterEpisodeMarkerInspectionAndViewModel();
        testProfileBackupEpisodeMarkerInspectionAndViewModel();
        testHunterAndBackupTrophyRoomInspection();
        testTrophyRoomInfoTextExport();
        testTrophyRoomActiveAndPersonalBestsViewModels();
        testTrophyRoomHeaviestAndSpeciesSummary();
        testTrophyRoomZoneAndMissionSummary();
        testTrophyRoomSexSummaryAndOverview();
        testTrophyRoomLightestAndRecent();
        testTrophyRoomExtremesAndFilteredView();
        testTrophyRoomWeightsLocationAndFilteredExport();
        testTrophyRoomWeightStatsAndSummary();
        testTrophyRoomBucketSummariesAndUniqueLists();
        testMenuControllerTrophyBucketSummaryExports();
        testMenuControllerTrophyBucketSnapshots();
        testTrophyBucketRankingAndExport();
        testTrophyBucketTopNAndRankedExport();
        testTrophyBucketTopExportAndBlankSpeciesKeyNormalization();
        testBlankSpeciesActorNameSortAndWeaponDisplayFallback();
        testUnknownBucketQueryConsistencyAndStoreAssets();
        testAsciiCaseAndDinopediaParentTrimming();
        testAsciiWhitespaceHelpers();
        testStrictAsciiIntAndCsvWhitespace();
        testTrophyViewUnknownFilterAndSessionBridgeBackfill();
        testCareerFlowWeaponSlotNormalizationAndGuards();
        testLookupTrimmingAndFinishHuntTrophySexNormalization();
        testSessionBridgeBlankVectorBackfillAndSingleTokenTrim();
        testTrophyRoomAndAdapterAsciiTrimming();
        testSessionBridgeCareerFlowStoreAndDinopediaTrimming();
        testScreenModelsAndControllerAsciiTrimming();
        testGameConfigAndDispatchActionAsciiTrimming();
        testProfileAdapterAndMainMenuDispatchAsciiTrimming();
        testSettingsSnapshotAndConfigViewsAsciiTrimming();
        testDinopediaAsciiTrimming();
        testMenuControllerDelimitedDispatchAsciiTrimming();
        testTrophyViewModelAsciiTrimming();
        testTrophyRoomExportAndInfoCardAsciiTrimming();
        testDiffProfileStatesAsciiTrimming();
        testCareerFlowAsciiTrimming();
        testScreenViewModelLookupsAndBlankEntryGating();
        testSandboxScriptLookupTrimmingAndBlankGuards();
        testMenuControllerSettingsAndBindLookupTrimming();
        testMenuControllerSettingAndBindMutatorTrimming();
        testMenuControllerLayoutMutatorTrimming();
        testMenuControllerConfigBackupAndPrefixTrimming();
        testMenuControllerProfileBackupAndEpisodeMarkerTrimming();
        testMenuControllerRemainingInputTrimming();
        testSandboxBindHelperTrimming();
        testSandboxLayoutMutatorTrimming();
        testSandboxNonLayoutMutatorTrimming();
        testLoadoutIdDeduplication();
        testLoadoutSlotNormalizationAndDispatch();
        testScreenModelsProfileBriefingAndLayoutDiffParity();
        testScreenModelsIdTrimAndDiffFormatParity();
        testScreenModelsControlDiffAndStoreLockReasonParity();
        testScreenModelsBlankBindsAndNulloptDiffParity();
        testScreenModelsBlankBindAndLayoutDiffs();
        testScreenModelsBlankCvarDiffs();
        testScreenModelsLayoutModeLabelAndCvarValueTrim();
        testScreenModelsBlankCommandControlBinds();
        testScreenModelsControlBindKeyDeduplication();
        testScreenModelsNoOpTrimmedDiffs();
        testTrophySignPreviewAssetKeys();
        testScreenModelsProfileDedupAndBriefingParity();
        testScreenModelsBackupDedupAndHunterTrimParity();
        testScreenModelsLastWinsDeduplication();
        testMenuControllerTitleAndOwnerTrimming();
        testMenuControllerDiffAndConfigSummaryTrimming();
        std::cout << "menus_saves_synthetic OK\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: " << ex.what() << '\n';
        return 1;
    }
}
