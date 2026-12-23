#include "profile_store.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace pp::input;
namespace fs = std::filesystem;

namespace {
void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}
template<class Operation>
void rejects(Operation op) {
    try { op(); } catch (const std::exception&) { return; }
    throw std::runtime_error("Invalid operation succeeded");
}
void write(const fs::path& file, const std::string& bytes) {
    check(!fs::exists(file), "Test path collision");
    std::ofstream out;
    out.exceptions(std::ios::badbit | std::ios::failbit);
    out.open(file, std::ios::binary);
    out << bytes;
    out.close();
}
std::string read(const fs::path& file) {
    std::ifstream input(file, std::ios::binary);
    check(input.good(), "Missing test file");
    return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
}
void futureGeneration(const fs::path& root) {
    const auto future = root / "pad-profile-4";
    check(fs::create_directories(future) && fs::create_directory(root / "pad-profile-7"),
          "Expected empty format test directory");
    const std::string bytes = "PP-Controller 6\nAnotherSetting 3\nFNV1a 68335222\n";
    write(future / "controls.txt", bytes);
    const auto baseline = scanProfiles(root);
    check(!baseline.latest && baseline.newest == 7 && baseline.skipped == 2, "Expected two unusable profiles");
    check(baseline.newer && baseline.newer->generation == 4 && baseline.newer->version == 6,
          "Lost protected generation behind a reservation");
    try {
        loadProfile(root, 4);
        throw std::runtime_error("Loaded unknown bindings");
    } catch (const ProfileUpgradeRequired& error) {
        check(error.newer == *baseline.newer, "Inconsistent newer format identification");
    }
    rejects([&] { saveProfile(root, ControllerProfile{}, &baseline); });
    rejects([&] { saveProfile(root, ControllerProfile{}); });
    check(!fs::exists(root / "pad-profile-8") && fs::is_empty(root / "pad-profile-7") &&
          read(future / "controls.txt") == bytes, "Newer profile was hidden by a rollback");
    std::cout << "Newer version behind a partial blocked both guarded and direct saves\n";
}

void run(const fs::path& root) {
    check(!scanProfiles(root).latest, "Unexpected profile");
    ControllerProfile draft;
    rejects([&] { saveProfile(root / "missing", draft); });
    draft.bindings[0] = Action::Pause;
    rejects([&] { saveProfile(root, draft); });
    draft.bindings[0] = Action::None;
    draft.sticks.lookDeadzone = std::numeric_limits<float>::quiet_NaN();
    rejects([&] { saveProfile(root, draft); });
    check(fs::is_empty(root), "Rejected draft wrote files");
    futureGeneration(root / "future");

    const auto first = saveProfile(root, ControllerProfile{});
    check(first.generation == 1, "First generation");
    const auto original = root / "pad-profile-1" / "controls.txt";
    const auto bytes = read(original);
    check(bytes.find("South LegacyQ\n") != std::string::npos, "Missing named bindings");
    // Reconstruct the previous default file using its original Mac checksum.
    const auto legacy = root / "legacy";
    check(fs::create_directories(legacy / "pad-profile-1"), "Legacy path collision");
    auto v1 = bytes;
    v1.replace(0, 15, "PP-Controller 1");
    v1.erase(v1.find("LTRelease"), v1.find("South") - v1.find("LTRelease"));
    v1.replace(v1.find("FNV1a"), std::string::npos, "FNV1a 1523378162\n");
    const auto older = legacy / "pad-profile-1" / "controls.txt";
    write(older, v1);
    const auto restored = loadProfile(legacy, 1);
    check(restored.profile.triggers.left.press == 55 && restored.profile.triggers.right.release == 40,
          "Wrong legacy defaults");
    saveProfile(legacy, restored.profile);
    check(read(older) == v1 && read(legacy / "pad-profile-2" / "controls.txt") == bytes,
          "Migration changed legacy data");
    auto v2 = bytes;
    v2.replace(0, 15, "PP-Controller 2");
    v2.erase(v2.find("MoveCurve"), v2.find("South") - v2.find("MoveCurve"));
    v2.replace(v2.find("FNV1a"), std::string::npos, "FNV1a 2437117893\n");
    const auto previous = legacy / "pad-profile-3" / "controls.txt";
    check(fs::create_directory(previous.parent_path()), "Legacy path collision");
    write(previous, v2);
    const auto migrated = loadProfile(legacy, 3);
    check(migrated.profile.sticks.moveCurve == StickCurve::Linear &&
          migrated.profile.sticks.lookCurve == StickCurve::Linear, "Wrong version 2 curves");
    saveProfile(legacy, migrated.profile);
    check(read(previous) == v2 && read(legacy / "pad-profile-4" / "controls.txt") == bytes,
          "Migration changed version 2 data");
    auto v3 = bytes;
    v3.replace(0, 15, "PP-Controller 3");
    v3.erase(v3.find("ToggleWalk"), v3.find("South") - v3.find("ToggleWalk"));
    v3.replace(v3.find("FNV1a"), std::string::npos, "FNV1a 3315060862\n");
    const auto curves = legacy / "pad-profile-5" / "controls.txt";
    check(fs::create_directory(curves.parent_path()), "Legacy path collision");
    write(curves, v3);
    const auto prior = loadProfile(legacy, 5);
    for (const auto& olderProfile : {restored.profile, migrated.profile, prior.profile})
        check(!olderProfile.toggleWalk && !olderProfile.toggleCrouch, "Legacy profile enabled toggles");
    saveProfile(legacy, prior.profile);
    check(read(curves) == v3 && read(legacy / "pad-profile-6" / "controls.txt") == bytes,
          "Migration changed version 3 data");
    draft.toggleWalk = true;
    draft.sticks = {.31111112f, .95f, 1079.775f, 0, true, true, StickCurve::Quadratic, StickCurve::Cubic};
    draft.triggers = {{15, 35}, {65, 90}};
    draft.bindings[3] = Action::Secondary;
    std::swap(draft.bindings[firstSlot], draft.bindings[firstExtra]);
    saveProfile(root, draft);
    auto scan = scanProfiles(root);
    check(scan.latest && scan.latest->generation == 2 && !scan.skipped, "Wrong generation after restart");
    const auto& p = scan.latest->profile;
    check(p.toggleWalk && !p.toggleCrouch, "Walk and Crouch settings changed");
    check(p.triggers.left.release == 15 && p.triggers.left.press == 35 &&
          p.triggers.right.release == 65 && p.triggers.right.press == 90, "Thresholds changed");
    check(p.sticks.moveCurve == StickCurve::Quadratic && p.sticks.lookCurve == StickCurve::Cubic,
          "Curves changed");
    check(p.bindings == draft.bindings && p.sticks.swapSticks && p.sticks.invertStickY &&
          p.sticks.moveDeadzone == draft.sticks.moveDeadzone && p.sticks.lookDeadzone == .95f &&
          p.sticks.yawPerSecond == draft.sticks.yawPerSecond && p.sticks.pitchPerSecond == 0,
          "Round trip changed data");

    unsigned id = 2;
    const auto corrupt = [&](const std::string& content, bool partial = false) {
        const auto dir = root / ("pad-profile-" + std::to_string(++id));
        check(fs::create_directory(dir), "Test collision");
        write(dir / (partial ? "controls.partial" : "controls.txt"), content);
        rejects([&] { loadProfile(root, id); });
    };
    corrupt(bytes, true); // interruption between readback and publication
    corrupt(bytes.substr(0, bytes.size() / 2));
    corrupt(bytes + "extra\n");
    corrupt(std::string(4097, 'x'));
    const auto change = [&](std::string before, std::string after) {
        auto edited = bytes;
        edited.replace(edited.find(before), before.size(), after);
        corrupt(edited);
    };
    change("PP-Controller 4", "PP-Controller 5");
    change("ToggleWalk 0", "ToggleWalk 2");
    change("ToggleCrouch 0", "ToggleCrouch 1");
    change("MoveCurve 0", "MoveCurve -1");
    change("LookCurve 0", "LookCurve 3");
    change("RTRelease 40", "RTRelease 55");
    change("LTPress 55", "LTPress -2147483648");
    change("Yaw 180", "Yaw 181"); // valid value with stale checksum
    change("Yaw 180", "Yaw 1081");
    change("Swap 0", "Swap 2");
    change("South LegacyQ", "South Pause");
    change("South LegacyQ", "South Slot1");
    change("South LegacyQ", "East LegacyQ");
    change("LegacyQ", "Unknown");
    scan = scanProfiles(root);
    check(scan.latest && scan.latest->generation == 2 && scan.skipped == id - 2,
          "Corruption masked previous generation");
    const auto rollback = loadProfile(root, 1);
    const auto saved = saveProfile(root, rollback.profile);
    scan = scanProfiles(root);
    check(saved.generation == id + 1 && scan.latest && scan.latest->generation == id + 1 &&
          !scan.skipped && scan.latest->profile.bindings == ControllerProfile{}.bindings,
          "Rollback publication");
    check(read(original) == bytes && loadProfile(root, 2).profile.bindings == draft.bindings,
          "Rollback damaged earlier files");
    write(root / "pad-profile-18446744073709551615", "reserved");
    rejects([&] { saveProfile(root, draft); });
    check(scanProfiles(root).skipped == 1, "Overflow generation ignored");
}
} // namespace

int main() {
    try {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto root = fs::current_path() / ("profile tests " + std::to_string(stamp));
        check(fs::create_directory(root), "Expected a fresh test directory");
        run(root);
        std::cout << "Controller profile readback and recovery passed in " << root << '\n';
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
