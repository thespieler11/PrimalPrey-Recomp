#include "controls_menu.hpp"
#include <chrono>
#include <fstream>
#include <future>
#include <iostream>

using namespace pp::input;
namespace fs = std::filesystem;
namespace {
void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

// Feed the menu directly. No driver, controller, keyboard or window is opened.
struct Editor {
    ControllerSession session{{Backend::XInput, 0}};
    ControlsMenu menu;
    explicit Editor(ControllerSetup setup) : menu(setup.menu) {
        session.setProfile(setup.profile);
        send(MenuEvent::None);
    }
    void send(MenuEvent event) {
        ControllerFrame frame{};
        frame.pauseEpoch = session.pauseEpoch();
        frame.menu = event;
        menu.update(session, frame);
    }
    void edit(SettingsRow row) {
        require(menu.page() == Page::Pause, "Expected Pause");
        send(MenuEvent::Down);
        send(MenuEvent::Confirm);
        require(menu.page() == Page::Controls, "Expected Controls");
        for (std::size_t i = 0; i < index(SettingsRow::Apply); ++i) {
            if (i == index(row)) send(MenuEvent::Right);
            send(MenuEvent::Down);
        }
        require(menu.canUndo() && menu.row() == index(SettingsRow::Apply), "Expected edited draft");
    }
    void apply(std::uint64_t generation) {
        send(MenuEvent::Confirm);
        require(menu.savedGeneration() == generation && menu.page() == Page::Pause &&
                session.paused(), "Unexpected Apply result");
    }
    void expectConflict() {
        const auto saved = menu.savedGeneration();
        for (int retry = 0; retry < 2; ++retry) {
            try { send(MenuEvent::Confirm); }
            catch (const ProfileConflict&) {
                require(menu.savedGeneration() == saved && menu.canUndo() && session.paused() &&
                        menu.page() == Page::Controls && menu.row() == index(SettingsRow::Apply) &&
                        menu.draft().toggleCrouch && !session.profile().toggleCrouch,
                        "Conflict modified active profile, draft or pause state");
                continue;
            }
            throw std::runtime_error("Stale Apply accepted");
        }
    }
};

void competingEditors(const fs::path& root) {
    Editor first(openControllerSettings(root)), second(openControllerSettings(root));
    first.edit(SettingsRow::WalkMode);
    second.edit(SettingsRow::CrouchMode);
    first.apply(1);
    second.expectConflict();
    first.edit(SettingsRow::InvertY);
    first.apply(2);
    const auto setup = openControllerSettings(root);
    require(setup.generation == 2 && setup.profile.toggleWalk && setup.profile.sticks.invertStickY &&
            !setup.profile.toggleCrouch, "Restart lost the winning edits");
    std::cout << "Stale draft and retry blocked, same editor reapplied, generation 2 reopened\n";
}

void interrupted(const fs::path& root) {
    Editor stale(openControllerSettings(root));
    stale.edit(SettingsRow::CrouchMode);
    const auto pending = root / "pad-profile-7";
    require(fs::create_directory(pending), "Reservation failed");
    const auto source = root / "pad-profile-1" / "controls.txt";
    fs::copy_file(source, pending / "controls.partial");
    stale.expectConflict();
    Editor recovery(openControllerSettings(root, ProfileRecovery::LastVerified));
    Editor defaults(openControllerSettings(root, ProfileRecovery::Defaults));
    recovery.edit(SettingsRow::CrouchMode);
    defaults.edit(SettingsRow::CrouchMode);
    // A late publisher finishes while recovery is being reviewed. The highest
    // directory number alone cannot detect this change.
    fs::copy_file(source, pending / "controls.txt");
    recovery.expectConflict();
    defaults.expectConflict();
    require(openControllerSettings(root).generation == 7 && !fs::exists(root / "pad-profile-8"),
            "Stale editor created an extra generation");
    std::cout << "New partial blocked Apply, late publication invalidated both recovery drafts\n";

    const auto broken = root / "pad-profile-13";
    require(fs::create_directory(broken), "Sparse reservation failed");
    const auto partial = broken / "controls.partial";
    std::ofstream(partial, std::ios::binary) << "unfinished";
    Editor recovered(openControllerSettings(root, ProfileRecovery::LastVerified));
    recovered.edit(SettingsRow::CrouchMode);
    recovered.apply(14);
    const auto setup = openControllerSettings(root);
    require(setup.generation == 14 && setup.profile.toggleWalk && setup.profile.toggleCrouch &&
            fs::file_size(partial) == 10 && !fs::exists(broken / "controls.txt"),
            "Recovery damaged partial or lost verified settings");
    std::cout << "Explicit recovery skipped gap, preserved partial 13 and reopened generation 14\n";
}

void concurrent(const fs::path& root) {
    const auto baseline = scanProfiles(root);
    std::promise<void> start;
    const auto ready = start.get_future().share();
    auto publish = [&](bool invert) {
        auto profile = baseline.latest->profile;
        profile.sticks.invertStickY = invert;
        ready.wait();
        try { return saveProfile(root, profile, &baseline).generation; }
        catch (const ProfileConflict&) { return std::uint64_t{0}; }
    };
    auto a = std::async(std::launch::async, publish, true);
    start.set_value();
    const auto second = publish(false), first = a.get();
    const auto setup = openControllerSettings(root);
    require(((first == 15 && !second) || (second == 15 && !first)) &&
            setup.generation == 15 && setup.profile.sticks.invertStickY == (first != 0),
            "Concurrent publication lost the winning profile");
    std::cout << "Two writers from generation 14 produced one verified generation 15 and one conflict\n";
}

void rollback(const fs::path& root) {
    // Two copies can have the same generation number but different valid content.
    const auto other = root / "other";
    require(fs::create_directories(other / "pad-profile-15"), "Expected other profile copy");
    fs::copy_file(root / "pad-profile-1" / "controls.txt", other / "pad-profile-15" / "controls.txt");
    const auto mismatched = scanProfiles(other);
    require(mismatched.latest && mismatched.latest->generation == 15, "Expected valid alternate save");
    const auto older = loadProfile(root, 2);
    bool rejected = false;
    try { saveProfile(root, older.profile, &mismatched); }
    catch (const ProfileConflict&) { rejected = true; }
    require(rejected && !fs::exists(root / "pad-profile-16"), "Mismatched rollback accepted");
    const auto reviewed = scanProfiles(root);
    const auto restored = saveProfile(root, older.profile, &reviewed);
    const auto setup = openControllerSettings(root);
    require(restored.generation == 16 && setup.generation == 16 && !setup.profile.toggleCrouch &&
            setup.profile.sticks.invertStickY && loadProfile(root, 15).profile.toggleCrouch,
            "Guarded rollback damaged the winning save");
    std::cout << "Different content at generation 15 blocked rollback, reviewed restore published 16\n";
}
} // namespace

int main() try {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::current_path() / ("profile conflicts " + std::to_string(stamp));
    require(fs::create_directory(root), "Expected fresh fixture directory");
    std::cout << "Offline diagnostic in " << root << '\n';
    competingEditors(root);
    interrupted(root);
    concurrent(root);
    rollback(root);
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
