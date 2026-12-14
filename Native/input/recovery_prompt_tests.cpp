#include "controller_driver.hpp"
#include <chrono>
#include <iostream>
#include <stdexcept>

using namespace pp::input;
namespace fs = std::filesystem;
namespace {
void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

struct Player {
    XInputDriver driver;
    const ControllerHost& host = driver.host();
    const ControlsMenu& menu = host.menu();

    explicit Player(ControllerSetup setup) : driver(setup.menu, setup.profile) {
        tick();
        tap(Control::South);
        tick();
        require(host.selected().has_value(), "Synthetic selection failed");
    }
    void tick(Control first = Control::Count, Control second = Control::Count) {
        Pad pad;
        pad.connected = true;
        for (auto key : {first, second})
            if (key != Control::Count) pad.buttons.set(index(key));
        const auto output = driver.tickWithReader(1.f / 60, [&](std::uint32_t id) {
            return id == 0 ? pad : Pad{};
        });
        require(!output && host.paused(), "Recovery leaked gameplay or resumed");
    }
    void tap(Control button) {
        tick(button);
        tick();
    }
    void expect(RecoveryRow row, std::size_t skipped, bool changed) const {
        const auto* scan = menu.pendingRecovery();
        require(scan && scan->skipped == skipped && menu.row() == index(row) &&
                menu.recoveryChanged() == changed && !menu.savedGeneration(),
                "Unexpected recovery choices");
    }
};

void latePublication(const fs::path& root) {
    ControllerProfile previous;
    previous.toggleWalk = true;
    saveProfile(root, previous);
    const auto pending = root / "pad-profile-2";
    require(fs::create_directory(pending), "Expected new reservation");
    Player player(openControllerSettings(root, ProfileRecovery::Prompt));
    player.expect(RecoveryRow::Cancel, 1, false);
    player.tap(Control::Up);
    player.expect(RecoveryRow::LastVerified, 1, false);
    player.tick(Control::Back, Control::Start);
    player.tick(Control::South);
    player.tick();
    player.expect(RecoveryRow::LastVerified, 1, false);
    // Keep the same highest directory number but complete a different profile.
    const auto other = root / "source";
    require(fs::create_directory(other), "Expected fresh source");
    ControllerProfile newer;
    newer.toggleCrouch = true;
    saveProfile(other, newer);
    fs::copy_file(other / "pad-profile-1" / "controls.txt", pending / "controls.txt");
    player.tick(Control::South);
    player.tick(Control::South);
    player.expect(RecoveryRow::Cancel, 0, true);
    require(player.menu.pendingRecovery()->latest && player.menu.pendingRecovery()->latest->generation == 2 &&
            !player.host.profile().toggleCrouch && !player.host.profile().toggleWalk, "Stale choice activated");
    player.tick();
    player.tap(Control::Up);
    player.tick(Control::South);
    player.tick(Control::South);
    player.tick();
    require(player.menu.page() == Page::Pause && player.host.profile().toggleCrouch &&
            !player.host.profile().toggleWalk && !player.menu.savedGeneration() &&
            !fs::exists(root / "pad-profile-3"), "Fresh choice failed or published");
    Player clean(openControllerSettings(root, ProfileRecovery::Prompt));
    require(clean.menu.page() == Page::Pause && clean.host.profile().toggleCrouch, "Clean restart failed");
    std::cout << "Late publication refreshed choices. Held Confirm and Select+Start stayed paused.\n";
}

void missingProfile(const fs::path& root) {
    require(fs::create_directories(root / "pad-profile-3"), "Expected empty reservation");
    Player player(openControllerSettings(root, ProfileRecovery::Prompt));
    player.tap(Control::Up);
    player.expect(RecoveryRow::Defaults, 1, false);
    require(!player.menu.pendingRecovery()->latest, "Offered missing profile");
    require(fs::create_directory(root / "pad-profile-5"), "Expected second reservation");
    player.tap(Control::South);
    player.expect(RecoveryRow::Cancel, 2, true);
    player.tap(Control::Down);
    player.tick(Control::South, Control::West);
    player.tick();
    player.expect(RecoveryRow::Defaults, 2, true);
    player.tap(Control::South);
    require(player.menu.page() == Page::Pause && !player.menu.savedGeneration() &&
            !fs::exists(root / "pad-profile-6"), "Defaults wrote a generation");
    player.tap(Control::Down);
    player.tap(Control::South);
    player.tap(Control::Right);
    player.tap(Control::Up);
    player.tap(Control::Up);
    require(player.menu.page() == Page::Controls && player.menu.row() == index(SettingsRow::Apply),
            "Could not reach Apply after recovery");
    player.tap(Control::South);
    const auto reopened = openControllerSettings(root);
    require(player.menu.savedGeneration() == 6 && reopened.generation == 6 &&
            reopened.profile.sticks.moveDeadzone == .21f && fs::is_empty(root / "pad-profile-3") &&
            fs::is_empty(root / "pad-profile-5"), "Apply lost refreshed baseline or damaged reservations");
    std::cout << "Missing profile hid LastVerified. Fresh Defaults confirmation stayed read-only until Apply.\n";
}

void interrupted(const fs::path& root) {
    require(fs::create_directory(root / "pad-profile-4"), "Expected pending profile");
    Player player(openControllerSettings(root, ProfileRecovery::Prompt));
    player.tap(Control::Up);
    player.driver.setInterrupted(Interruption::Overlay, true);
    player.driver.setInterrupted(Interruption::FocusLost, true);
    player.driver.setInterrupted(Interruption::Overlay, false);
    player.tick(Control::South);
    player.driver.setInterrupted(Interruption::FocusLost, false);
    player.tick(Control::South);
    player.tick();
    player.expect(RecoveryRow::Cancel, 1, false);
    player.tap(Control::Up);
    player.driver.lostSlot(0);
    player.tick();
    player.tap(Control::South);
    player.tick();
    require(player.host.selected().has_value(), "Repick failed");
    player.expect(RecoveryRow::Cancel, 1, false);
    player.tap(Control::East);
    player.tap(Control::South);
    player.driver.setInterrupted(Interruption::Overlay, true);
    player.driver.setInterrupted(Interruption::Overlay, false);
    player.tick();
    player.tap(Control::South);
    require(player.menu.page() == Page::RecoveryCancelled && !player.menu.savedGeneration() &&
            !fs::exists(root / "pad-profile-5"), "Cancellation unlocked settings or gameplay");
    std::cout << "Interruption and repick reset the selection. Cancellation kept gameplay blocked.\n";
}
} // namespace

int main() try {
    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto root = fs::current_path() / ("recovery prompt " + std::to_string(stamp));
    require(fs::create_directory(root), "Expected fresh test directory");
    std::cout << "Offline recovery diagnostic in " << root << '\n';
    latePublication(root);
    missingProfile(root / "empty");
    interrupted(root);
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
