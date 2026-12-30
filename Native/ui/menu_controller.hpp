#pragma once

#include "profile/profile_adapter.hpp"
#include "profile/sandbox_io.hpp"
#include "ui/career_flow.hpp"
#include "ui/dinopedia.hpp"
#include "ui/flow_trace.hpp"
#include "ui/screen_models.hpp"
#include "ui/session_bridge.hpp"
#include "ui/store_assets.hpp"
#include "ui/trophy_room.hpp"

#include <charconv>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp::ui {

// Stateful controller wiring renderer-agnostic ScreenViewModel actions to
// CareerFlow and the strictly sandboxed SandboxProfileStore.
//
// Binary / string citations (_local_disasm/strings_gameplay.txt):
//   0x005F11EC  "deletehunterconfirm"
//   0x005F1200  "layout h create_hunter screens.scr:confirmdeletehunter"
//   0x005F4E90  "last_mission"
//   0x005F4EA0  "last_hunter"
//   0x005F8950  "last_mission"
class MenuController {
public:
    MenuController(const profile::SandboxProfileStore& store,
                   const CareerCatalog& catalog,
                   const DinopediaCatalog* dinopedia = nullptr,
                   bool enforceEpisodeGate = true)
        : store_(store),
          catalog_(catalog),
          dinopedia_(dinopedia),
          enforceEpisodeGate_(enforceEpisodeGate) {}

    CareerFlow& flow() noexcept { return flow_; }
    const CareerFlow& flow() const noexcept { return flow_; }
    ScreenId currentScreen() const noexcept { return flow_.currentScreen(); }

    const std::optional<std::string>& pendingDeleteHunter() const noexcept {
        return pendingDeleteHunter_;
    }
    bool isConfirmingDeleteHunter() const noexcept {
        return pendingDeleteHunter_.has_value();
    }

    const std::string& lastStatusMessage() const noexcept { return lastStatus_; }
    bool enforceEpisodeGate() const noexcept { return enforceEpisodeGate_; }
    void setEnforceEpisodeGate(bool enforce) noexcept { enforceEpisodeGate_ = enforce; }

    TrophySortOrder trophySortOrder() const noexcept { return trophySortOrder_; }
    void setTrophySortOrder(TrophySortOrder order) noexcept { trophySortOrder_ = order; }
    const std::string& trophySpeciesFilter() const noexcept { return trophySpeciesFilter_; }
    void setTrophySpeciesFilter(std::string_view species) {
        const std::string_view trimmed = trimAscii(species);
        if (trimmed.empty()) {
            trophySpeciesFilter_.clear();
            return;
        }
        trophySpeciesFilter_.assign(trimmed);
    }
    void clearTrophySpeciesFilter() noexcept { trophySpeciesFilter_.clear(); }

    const StoreAssetReport* storeAssetReport() const noexcept { return storeAssets_; }
    void setStoreAssetReport(const StoreAssetReport* report) noexcept { storeAssets_ = report; }

    std::optional<bool> dinopediaDietFilter() const noexcept { return dinopediaDietFilter_; }
    void setDinopediaDietFilter(std::optional<bool> carnivoreFilter) noexcept {
        dinopediaDietFilter_ = carnivoreFilter;
    }
    void clearDinopediaDietFilter() noexcept { dinopediaDietFilter_.reset(); }

    void resetFilters() {
        trophySpeciesFilter_.clear();
        dinopediaDietFilter_.reset();
        lastStatus_ = "Cleared filters";
        recordTrace(flow_.currentScreen(), flow_.currentScreen(), "reset_filters", {}, true,
                    lastStatus_);
    }

    ScreenFlowTrace* flowTrace() const noexcept { return flowTrace_; }
    void setFlowTrace(ScreenFlowTrace* trace) noexcept { flowTrace_ = trace; }

    // Returns nullopt if no HuntBriefing is active; falls back to default
    // SettingsSnapshot values if config.cfg is missing, corrupt, or unreadable.
    std::optional<HuntLaunchDescriptor> buildLaunchDescriptor() const {
        const SettingsSnapshot settings = loadSettings();
        return CareerSessionBridge::buildDescriptor(flow_, &settings);
    }

    std::optional<TrophyRoomInfoCard> inspectTrophyActor(std::string_view actorName) const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const auto gallery = TrophyRoomGallery::build(flow_.activeProfile()->trophies);
        return gallery.buildInfoCardByActor(actorName);
    }

    // Loads a hunter profile from disk and returns the Trophy Room info card for
    // the specified actor name, or std::nullopt if blank, missing, corrupt, or unmatched.
    std::optional<TrophyRoomInfoCard> inspectHunterTrophyActor(std::string_view hunterName,
                                                               std::string_view actorName) const {
        const std::string_view trimmedHunter = trimAscii(hunterName);
        const std::string_view trimmedActor = trimAscii(actorName);
        if (trimmedHunter.empty() || trimmedActor.empty()) {
            return std::nullopt;
        }
        const auto state = loadProfileState(trimmedHunter);
        if (!state.has_value()) {
            return std::nullopt;
        }
        const auto gallery = TrophyRoomGallery::build(state->trophies);
        return gallery.buildInfoCardByActor(trimmedActor);
    }

    // Loads a profile backup snapshot from disk and returns the Trophy Room info
    // card for the specified actor name, or std::nullopt if blank, missing, corrupt, or unmatched.
    std::optional<TrophyRoomInfoCard> inspectProfileBackupTrophyActor(
        std::string_view snapshotName,
        std::string_view actorName) const {
        const std::string_view trimmedSnapshot = trimAscii(snapshotName);
        const std::string_view trimmedActor = trimAscii(actorName);
        if (trimmedSnapshot.empty() || trimmedActor.empty()) {
            return std::nullopt;
        }
        const auto state = loadProfileBackupState(trimmedSnapshot);
        if (!state.has_value()) {
            return std::nullopt;
        }
        const auto gallery = TrophyRoomGallery::build(state->trophies);
        return gallery.buildInfoCardByActor(trimmedActor);
    }

    // Builds a Trophy Room view model for the active in-memory profile without
    // modifying screen state. Returns std::nullopt if no active profile is loaded.
    std::optional<ScreenViewModel> buildActiveTrophyRoomViewModel(
        TrophySortOrder sort = TrophySortOrder::SlotIndex,
        std::string_view speciesFilter = {}) const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const auto& active = *flow_.activeProfile();
        return buildTrophyRoomViewModelFor(active, "active_trophy_room", "Trophy Room",
                                           "Hunter: ", active.name, sort, speciesFilter);
    }

    // Builds a personal-bests view model for the active in-memory profile.
    // Returns std::nullopt if no active profile is loaded.
    std::optional<ScreenViewModel> buildActiveTrophyPersonalBestsViewModel(
        std::string_view title = "Personal Bests") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const auto& active = *flow_.activeProfile();
        return buildTrophyPersonalBestsViewModelFor(
            active, "active_trophy_personal_bests", title, "Hunter: ", active.name);
    }

    // Builds a personal-bests view model for a persisted hunter profile without
    // mutating active in-memory state. Returns std::nullopt if blank, missing, or corrupt.
    std::optional<ScreenViewModel> buildHunterTrophyPersonalBestsViewModel(
        std::string_view hunterName,
        std::string_view title = "Personal Bests") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyPersonalBestsViewModelFor(
            *state, "profile_trophy_personal_bests", title, "Hunter: ", state->name);
    }

    // Builds a personal-bests view model for a persisted profile backup snapshot
    // without mutating active in-memory state. Returns std::nullopt if blank, missing, or corrupt.
    std::optional<ScreenViewModel> buildProfileBackupTrophyPersonalBestsViewModel(
        std::string_view snapshotName,
        std::string_view title = "Backup Personal Bests") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyPersonalBestsViewModelFor(
            *state, "profile_backup_trophy_personal_bests", title, "Snapshot: ", snapshotName);
    }

    // Builds a Trophy Room view model for a persisted hunter profile without
    // modifying the active in-memory profile. Returns std::nullopt if blank,
    // missing, or corrupt.
    std::optional<ScreenViewModel> buildHunterTrophyRoomViewModel(
        std::string_view hunterName,
        TrophySortOrder sort = TrophySortOrder::SlotIndex,
        std::string_view speciesFilter = {}) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyRoomViewModelFor(*state, "profile_trophy_room", "Trophy Room",
                                           "Hunter: ", state->name, sort, speciesFilter);
    }

    // Builds a Trophy Room view model for a persisted profile backup snapshot
    // without modifying the active in-memory profile. Returns std::nullopt if
    // blank, missing, or corrupt.
    std::optional<ScreenViewModel> buildProfileBackupTrophyRoomViewModel(
        std::string_view snapshotName,
        TrophySortOrder sort = TrophySortOrder::SlotIndex,
        std::string_view speciesFilter = {}) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyRoomViewModelFor(*state, "profile_backup_trophy_room",
                                           "Backup Trophy Room", "Snapshot: ", snapshotName,
                                           sort, speciesFilter);
    }

    // Exports formatted Trophy Room info text (screens.scr:trophyroominfo / 0x005FAFB4)
    // for the active in-memory profile, or std::nullopt if no active profile is loaded.
    std::optional<std::string> exportActiveTrophyRoomInfoText(
        TrophySortOrder sort = TrophySortOrder::SlotIndex,
        std::string_view speciesFilter = {}) const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        return TrophyRoomGallery::build(flow_.activeProfile()->trophies)
            .exportInfoText(sort, speciesFilter);
    }

    // Loads a persisted hunter profile from disk without mutating active in-memory
    // state and exports its formatted Trophy Room info text. Returns std::nullopt if
    // blank, missing, or corrupt.
    std::optional<std::string> exportHunterTrophyRoomInfoText(
        std::string_view hunterName,
        TrophySortOrder sort = TrophySortOrder::SlotIndex,
        std::string_view speciesFilter = {}) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return TrophyRoomGallery::build(state->trophies).exportInfoText(sort, speciesFilter);
    }

    // Loads a persisted profile backup snapshot from disk without mutating active
    // in-memory state and exports its formatted Trophy Room info text. Returns
    // std::nullopt if blank, missing, or corrupt.
    std::optional<std::string> exportProfileBackupTrophyRoomInfoText(
        std::string_view snapshotName,
        TrophySortOrder sort = TrophySortOrder::SlotIndex,
        std::string_view speciesFilter = {}) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return TrophyRoomGallery::build(state->trophies).exportInfoText(sort, speciesFilter);
    }

    // Exports filtered and sorted Trophy Room info text (species, sex, and
    // minimum weight) for the active in-memory profile, or std::nullopt if
    // no active profile is loaded.
    std::optional<std::string> exportActiveTrophyFilteredInfoText(
        std::string_view speciesFilter = {},
        std::string_view sexFilter = {},
        std::int32_t minWeight = 0,
        TrophySortOrder sort = TrophySortOrder::SlotIndex) const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        return TrophyRoomGallery::build(flow_.activeProfile()->trophies)
            .exportFilteredInfoText(sort, speciesFilter, sexFilter, minWeight);
    }

    // Loads a persisted hunter profile from disk without mutating active state
    // and exports filtered/sorted Trophy Room info text.
    std::optional<std::string> exportHunterTrophyFilteredInfoText(
        std::string_view hunterName,
        std::string_view speciesFilter = {},
        std::string_view sexFilter = {},
        std::int32_t minWeight = 0,
        TrophySortOrder sort = TrophySortOrder::SlotIndex) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return TrophyRoomGallery::build(state->trophies)
            .exportFilteredInfoText(sort, speciesFilter, sexFilter, minWeight);
    }

    // Loads a persisted profile backup snapshot from disk without mutating
    // active state and exports filtered/sorted Trophy Room info text.
    std::optional<std::string> exportProfileBackupTrophyFilteredInfoText(
        std::string_view snapshotName,
        std::string_view speciesFilter = {},
        std::string_view sexFilter = {},
        std::int32_t minWeight = 0,
        TrophySortOrder sort = TrophySortOrder::SlotIndex) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return TrophyRoomGallery::build(state->trophies)
            .exportFilteredInfoText(sort, speciesFilter, sexFilter, minWeight);
    }

    // Builds a Trophy Room view model filtered to a specific zone/map for the
    // active in-memory profile. Returns std::nullopt if inactive.
    std::optional<ScreenViewModel> buildActiveTrophyZoneViewModel(
        std::string_view zone,
        TrophySortOrder sort = TrophySortOrder::WeightDescending,
        std::string_view title = "Zone Trophies") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const auto& active = *flow_.activeProfile();
        return buildTrophyLocationViewModelFor(
            active, TrophyLocationKind::Zone, zone, sort,
            "active_trophy_zone", title, "Hunter: ", active.name);
    }

    // Builds a Trophy Room view model filtered to a specific zone/map for a
    // persisted hunter profile without mutating active state.
    std::optional<ScreenViewModel> buildHunterTrophyZoneViewModel(
        std::string_view hunterName,
        std::string_view zone,
        TrophySortOrder sort = TrophySortOrder::WeightDescending,
        std::string_view title = "Zone Trophies") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyLocationViewModelFor(
            *state, TrophyLocationKind::Zone, zone, sort,
            "profile_trophy_zone", title, "Hunter: ", state->name);
    }

    // Builds a Trophy Room view model filtered to a specific zone/map for a
    // persisted profile backup snapshot without mutating active state.
    std::optional<ScreenViewModel> buildProfileBackupTrophyZoneViewModel(
        std::string_view snapshotName,
        std::string_view zone,
        TrophySortOrder sort = TrophySortOrder::WeightDescending,
        std::string_view title = "Backup Zone Trophies") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyLocationViewModelFor(
            *state, TrophyLocationKind::Zone, zone, sort,
            "profile_backup_trophy_zone", title, "Snapshot: ", snapshotName);
    }

    // Builds a Trophy Room view model filtered to a specific mission for the
    // active in-memory profile. Returns std::nullopt if inactive.
    std::optional<ScreenViewModel> buildActiveTrophyMissionViewModel(
        std::string_view mission,
        TrophySortOrder sort = TrophySortOrder::WeightDescending,
        std::string_view title = "Mission Trophies") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const auto& active = *flow_.activeProfile();
        return buildTrophyLocationViewModelFor(
            active, TrophyLocationKind::Mission, mission, sort,
            "active_trophy_mission", title, "Hunter: ", active.name);
    }

    // Builds a Trophy Room view model filtered to a specific mission for a
    // persisted hunter profile without mutating active state.
    std::optional<ScreenViewModel> buildHunterTrophyMissionViewModel(
        std::string_view hunterName,
        std::string_view mission,
        TrophySortOrder sort = TrophySortOrder::WeightDescending,
        std::string_view title = "Mission Trophies") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyLocationViewModelFor(
            *state, TrophyLocationKind::Mission, mission, sort,
            "profile_trophy_mission", title, "Hunter: ", state->name);
    }

    // Builds a Trophy Room view model filtered to a specific mission for a
    // persisted profile backup snapshot without mutating active state.
    std::optional<ScreenViewModel> buildProfileBackupTrophyMissionViewModel(
        std::string_view snapshotName,
        std::string_view mission,
        TrophySortOrder sort = TrophySortOrder::WeightDescending,
        std::string_view title = "Backup Mission Trophies") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyLocationViewModelFor(
            *state, TrophyLocationKind::Mission, mission, sort,
            "profile_backup_trophy_mission", title, "Snapshot: ", snapshotName);
    }

    // Returns the Trophy Room info card for the overall heaviest trophy in the
    // active in-memory profile, or std::nullopt if inactive or empty.
    std::optional<TrophyRoomInfoCard> heaviestActiveTrophy() const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        return heaviestTrophyIn(*flow_.activeProfile());
    }

    // Returns the Trophy Room info card for the overall heaviest trophy in a
    // persisted hunter profile without mutating active state.
    std::optional<TrophyRoomInfoCard> heaviestHunterTrophy(std::string_view hunterName) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return heaviestTrophyIn(*state);
    }

    // Returns the Trophy Room info card for the overall heaviest trophy in a
    // persisted profile backup snapshot without mutating active state.
    std::optional<TrophyRoomInfoCard> heaviestProfileBackupTrophy(
        std::string_view snapshotName) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return heaviestTrophyIn(*state);
    }

    // Returns the Trophy Room info card for the overall lightest trophy in the
    // active in-memory profile, or std::nullopt if inactive or empty.
    std::optional<TrophyRoomInfoCard> lightestActiveTrophy() const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        return lightestTrophyIn(*flow_.activeProfile());
    }

    // Returns the Trophy Room info card for the overall lightest trophy in a
    // persisted hunter profile without mutating active state.
    std::optional<TrophyRoomInfoCard> lightestHunterTrophy(std::string_view hunterName) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return lightestTrophyIn(*state);
    }

    // Returns the Trophy Room info card for the overall lightest trophy in a
    // persisted profile backup snapshot without mutating active state.
    std::optional<TrophyRoomInfoCard> lightestProfileBackupTrophy(
        std::string_view snapshotName) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return lightestTrophyIn(*state);
    }

    // Builds a filtered and sorted Trophy Room view model (species, sex, and
    // minimum weight) for the active in-memory profile. Returns std::nullopt
    // if no active profile is loaded.
    std::optional<ScreenViewModel> buildActiveTrophyFilteredViewModel(
        std::string_view speciesFilter = {},
        std::string_view sexFilter = {},
        std::int32_t minWeight = 0,
        TrophySortOrder sort = TrophySortOrder::SlotIndex,
        std::string_view title = "Filtered Trophies") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const auto& active = *flow_.activeProfile();
        return buildTrophyFilteredViewModelFor(
            active, "active_trophy_filtered", title, "Hunter: ", active.name,
            speciesFilter, sexFilter, minWeight, sort);
    }

    // Builds a filtered and sorted Trophy Room view model for a persisted
    // hunter profile without mutating active state.
    std::optional<ScreenViewModel> buildHunterTrophyFilteredViewModel(
        std::string_view hunterName,
        std::string_view speciesFilter = {},
        std::string_view sexFilter = {},
        std::int32_t minWeight = 0,
        TrophySortOrder sort = TrophySortOrder::SlotIndex,
        std::string_view title = "Filtered Trophies") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyFilteredViewModelFor(
            *state, "profile_trophy_filtered", title, "Hunter: ", state->name,
            speciesFilter, sexFilter, minWeight, sort);
    }

    // Builds a filtered and sorted Trophy Room view model for a persisted
    // profile backup snapshot without mutating active state.
    std::optional<ScreenViewModel> buildProfileBackupTrophyFilteredViewModel(
        std::string_view snapshotName,
        std::string_view speciesFilter = {},
        std::string_view sexFilter = {},
        std::int32_t minWeight = 0,
        TrophySortOrder sort = TrophySortOrder::SlotIndex,
        std::string_view title = "Backup Filtered Trophies") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyFilteredViewModelFor(
            *state, "profile_backup_trophy_filtered", title, "Snapshot: ", snapshotName,
            speciesFilter, sexFilter, minWeight, sort);
    }

    // Returns the Trophy Room info card for the heaviest trophy of the given
    // species in the active in-memory profile, or std::nullopt if inactive,
    // species is blank/whitespace, or no matching trophy exists.
    std::optional<TrophyRoomInfoCard> heaviestActiveTrophyForSpecies(
        std::string_view species) const {
        const std::string_view trimmedSpecies = trimAscii(species);
        if (!flow_.activeProfile().has_value() || trimmedSpecies.empty()) {
            return std::nullopt;
        }
        return heaviestTrophyForSpeciesIn(*flow_.activeProfile(), trimmedSpecies);
    }

    // Returns the Trophy Room info card for the heaviest trophy of the given
    // species in a persisted hunter profile without mutating active state.
    std::optional<TrophyRoomInfoCard> heaviestHunterTrophyForSpecies(
        std::string_view hunterName,
        std::string_view species) const {
        const std::string_view trimmedHunter = trimAscii(hunterName);
        const std::string_view trimmedSpecies = trimAscii(species);
        if (trimmedHunter.empty() || trimmedSpecies.empty()) {
            return std::nullopt;
        }
        const auto state = loadProfileState(trimmedHunter);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return heaviestTrophyForSpeciesIn(*state, trimmedSpecies);
    }

    // Returns the Trophy Room info card for the heaviest trophy of the given
    // species in a persisted profile backup snapshot without mutating active state.
    std::optional<TrophyRoomInfoCard> heaviestProfileBackupTrophyForSpecies(
        std::string_view snapshotName,
        std::string_view species) const {
        const std::string_view trimmedSnapshot = trimAscii(snapshotName);
        const std::string_view trimmedSpecies = trimAscii(species);
        if (trimmedSnapshot.empty() || trimmedSpecies.empty()) {
            return std::nullopt;
        }
        const auto state = loadProfileBackupState(trimmedSnapshot);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return heaviestTrophyForSpeciesIn(*state, trimmedSpecies);
    }

    // Returns the Trophy Room info card for the lightest trophy of the given
    // species in the active in-memory profile, or std::nullopt if inactive,
    // species is blank/whitespace, or no matching trophy exists.
    std::optional<TrophyRoomInfoCard> lightestActiveTrophyForSpecies(
        std::string_view species) const {
        const std::string_view trimmedSpecies = trimAscii(species);
        if (!flow_.activeProfile().has_value() || trimmedSpecies.empty()) {
            return std::nullopt;
        }
        return lightestTrophyForSpeciesIn(*flow_.activeProfile(), trimmedSpecies);
    }

    // Returns the Trophy Room info card for the lightest trophy of the given
    // species in a persisted hunter profile without mutating active state.
    std::optional<TrophyRoomInfoCard> lightestHunterTrophyForSpecies(
        std::string_view hunterName,
        std::string_view species) const {
        const std::string_view trimmedHunter = trimAscii(hunterName);
        const std::string_view trimmedSpecies = trimAscii(species);
        if (trimmedHunter.empty() || trimmedSpecies.empty()) {
            return std::nullopt;
        }
        const auto state = loadProfileState(trimmedHunter);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return lightestTrophyForSpeciesIn(*state, trimmedSpecies);
    }

    // Returns the Trophy Room info card for the lightest trophy of the given
    // species in a persisted profile backup snapshot without mutating active state.
    std::optional<TrophyRoomInfoCard> lightestProfileBackupTrophyForSpecies(
        std::string_view snapshotName,
        std::string_view species) const {
        const std::string_view trimmedSnapshot = trimAscii(snapshotName);
        const std::string_view trimmedSpecies = trimAscii(species);
        if (trimmedSnapshot.empty() || trimmedSpecies.empty()) {
            return std::nullopt;
        }
        const auto state = loadProfileBackupState(trimmedSnapshot);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return lightestTrophyForSpeciesIn(*state, trimmedSpecies);
    }

    // Builds a most-recently-recorded Trophy Room view model (reverse slot order,
    // capped at maxCount) for the active in-memory profile. Returns std::nullopt
    // if no active profile is loaded.
    std::optional<ScreenViewModel> buildActiveTrophyRecentViewModel(
        std::size_t maxCount = 5,
        std::string_view title = "Recent Trophies") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const auto& active = *flow_.activeProfile();
        return buildTrophyRecentViewModelFor(
            active, "active_trophy_recent", title, "Hunter: ", active.name, maxCount);
    }

    // Builds a most-recently-recorded Trophy Room view model for a persisted
    // hunter profile without mutating active state.
    std::optional<ScreenViewModel> buildHunterTrophyRecentViewModel(
        std::string_view hunterName,
        std::size_t maxCount = 5,
        std::string_view title = "Recent Trophies") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyRecentViewModelFor(
            *state, "profile_trophy_recent", title, "Hunter: ", state->name, maxCount);
    }

    // Builds a most-recently-recorded Trophy Room view model for a persisted
    // profile backup snapshot without mutating active state.
    std::optional<ScreenViewModel> buildProfileBackupTrophyRecentViewModel(
        std::string_view snapshotName,
        std::size_t maxCount = 5,
        std::string_view title = "Backup Recent Trophies") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyRecentViewModelFor(
            *state, "profile_backup_trophy_recent", title, "Snapshot: ", snapshotName, maxCount);
    }

    // Builds a species-grouped Trophy Room summary view model for the active
    // in-memory profile. Returns std::nullopt if no active profile is loaded.
    std::optional<ScreenViewModel> buildActiveTrophySpeciesSummaryViewModel(
        std::string_view title = "Trophy Species Summary") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const auto& active = *flow_.activeProfile();
        return buildTrophySpeciesSummaryViewModelFor(
            active, "active_trophy_species_summary", title, "Hunter: ", active.name);
    }

    // Builds a species-grouped Trophy Room summary view model for a persisted
    // hunter profile without mutating active state.
    std::optional<ScreenViewModel> buildHunterTrophySpeciesSummaryViewModel(
        std::string_view hunterName,
        std::string_view title = "Trophy Species Summary") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophySpeciesSummaryViewModelFor(
            *state, "profile_trophy_species_summary", title, "Hunter: ", state->name);
    }

    // Builds a species-grouped Trophy Room summary view model for a persisted
    // profile backup snapshot without mutating active state.
    std::optional<ScreenViewModel> buildProfileBackupTrophySpeciesSummaryViewModel(
        std::string_view snapshotName,
        std::string_view title = "Backup Trophy Species Summary") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophySpeciesSummaryViewModelFor(
            *state, "profile_backup_trophy_species_summary", title, "Snapshot: ", snapshotName);
    }

    // Builds a zone/map-grouped Trophy Room summary view model for the active
    // in-memory profile. Returns std::nullopt if no active profile is loaded.
    std::optional<ScreenViewModel> buildActiveTrophyZoneSummaryViewModel(
        std::string_view title = "Trophy Zone Summary") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const auto& active = *flow_.activeProfile();
        return buildTrophyGroupSummaryViewModelFor(
            active, "active_trophy_zone_summary", title, "Hunter: ", active.name,
            "Zones: ", TrophyGroupKind::Zone);
    }

    // Builds a zone/map-grouped Trophy Room summary view model for a persisted
    // hunter profile without mutating active state.
    std::optional<ScreenViewModel> buildHunterTrophyZoneSummaryViewModel(
        std::string_view hunterName,
        std::string_view title = "Trophy Zone Summary") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyGroupSummaryViewModelFor(
            *state, "profile_trophy_zone_summary", title, "Hunter: ", state->name,
            "Zones: ", TrophyGroupKind::Zone);
    }

    // Builds a zone/map-grouped Trophy Room summary view model for a persisted
    // profile backup snapshot without mutating active state.
    std::optional<ScreenViewModel> buildProfileBackupTrophyZoneSummaryViewModel(
        std::string_view snapshotName,
        std::string_view title = "Backup Trophy Zone Summary") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyGroupSummaryViewModelFor(
            *state, "profile_backup_trophy_zone_summary", title, "Snapshot: ", snapshotName,
            "Zones: ", TrophyGroupKind::Zone);
    }

    // Builds a mission-grouped Trophy Room summary view model for the active
    // in-memory profile. Returns std::nullopt if no active profile is loaded.
    std::optional<ScreenViewModel> buildActiveTrophyMissionSummaryViewModel(
        std::string_view title = "Trophy Mission Summary") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const auto& active = *flow_.activeProfile();
        return buildTrophyGroupSummaryViewModelFor(
            active, "active_trophy_mission_summary", title, "Hunter: ", active.name,
            "Missions: ", TrophyGroupKind::Mission);
    }

    // Builds a mission-grouped Trophy Room summary view model for a persisted
    // hunter profile without mutating active state.
    std::optional<ScreenViewModel> buildHunterTrophyMissionSummaryViewModel(
        std::string_view hunterName,
        std::string_view title = "Trophy Mission Summary") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyGroupSummaryViewModelFor(
            *state, "profile_trophy_mission_summary", title, "Hunter: ", state->name,
            "Missions: ", TrophyGroupKind::Mission);
    }

    // Builds a mission-grouped Trophy Room summary view model for a persisted
    // profile backup snapshot without mutating active state.
    std::optional<ScreenViewModel> buildProfileBackupTrophyMissionSummaryViewModel(
        std::string_view snapshotName,
        std::string_view title = "Backup Trophy Mission Summary") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyGroupSummaryViewModelFor(
            *state, "profile_backup_trophy_mission_summary", title, "Snapshot: ", snapshotName,
            "Missions: ", TrophyGroupKind::Mission);
    }

    // Builds a sex-grouped Trophy Room summary view model for the active
    // in-memory profile. Returns std::nullopt if no active profile is loaded.
    std::optional<ScreenViewModel> buildActiveTrophySexSummaryViewModel(
        std::string_view title = "Trophy Sex Summary") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const auto& active = *flow_.activeProfile();
        return buildTrophyGroupSummaryViewModelFor(
            active, "active_trophy_sex_summary", title, "Hunter: ", active.name,
            "Sexes: ", TrophyGroupKind::Sex);
    }

    // Builds a sex-grouped Trophy Room summary view model for a persisted
    // hunter profile without mutating active state.
    std::optional<ScreenViewModel> buildHunterTrophySexSummaryViewModel(
        std::string_view hunterName,
        std::string_view title = "Trophy Sex Summary") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyGroupSummaryViewModelFor(
            *state, "profile_trophy_sex_summary", title, "Hunter: ", state->name,
            "Sexes: ", TrophyGroupKind::Sex);
    }

    // Builds a sex-grouped Trophy Room summary view model for a persisted
    // profile backup snapshot without mutating active state.
    std::optional<ScreenViewModel> buildProfileBackupTrophySexSummaryViewModel(
        std::string_view snapshotName,
        std::string_view title = "Backup Trophy Sex Summary") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyGroupSummaryViewModelFor(
            *state, "profile_backup_trophy_sex_summary", title, "Snapshot: ", snapshotName,
            "Sexes: ", TrophyGroupKind::Sex);
    }

    // Exports species-grouped Trophy Room summary text for the active profile.
    std::optional<std::string> exportActiveTrophySpeciesSummaryText(
        std::string_view heading = "Trophy Species Summary") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        return exportTrophySummaryTextFor(*flow_.activeProfile(), TrophyGroupKind::Species, heading);
    }

    // Exports species-grouped Trophy Room summary text for a persisted hunter.
    std::optional<std::string> exportHunterTrophySpeciesSummaryText(
        std::string_view hunterName,
        std::string_view heading = "Trophy Species Summary") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return exportTrophySummaryTextFor(*state, TrophyGroupKind::Species, heading);
    }

    // Exports species-grouped Trophy Room summary text for a backup snapshot.
    std::optional<std::string> exportProfileBackupTrophySpeciesSummaryText(
        std::string_view snapshotName,
        std::string_view heading = "Backup Trophy Species Summary") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return exportTrophySummaryTextFor(*state, TrophyGroupKind::Species, heading);
    }

    // Exports zone-grouped Trophy Room summary text for the active profile.
    std::optional<std::string> exportActiveTrophyZoneSummaryText(
        std::string_view heading = "Trophy Zone Summary") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        return exportTrophySummaryTextFor(*flow_.activeProfile(), TrophyGroupKind::Zone, heading);
    }

    // Exports zone-grouped Trophy Room summary text for a persisted hunter.
    std::optional<std::string> exportHunterTrophyZoneSummaryText(
        std::string_view hunterName,
        std::string_view heading = "Trophy Zone Summary") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return exportTrophySummaryTextFor(*state, TrophyGroupKind::Zone, heading);
    }

    // Exports zone-grouped Trophy Room summary text for a backup snapshot.
    std::optional<std::string> exportProfileBackupTrophyZoneSummaryText(
        std::string_view snapshotName,
        std::string_view heading = "Backup Trophy Zone Summary") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return exportTrophySummaryTextFor(*state, TrophyGroupKind::Zone, heading);
    }

    // Exports mission-grouped Trophy Room summary text for the active profile.
    std::optional<std::string> exportActiveTrophyMissionSummaryText(
        std::string_view heading = "Trophy Mission Summary") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        return exportTrophySummaryTextFor(*flow_.activeProfile(), TrophyGroupKind::Mission, heading);
    }

    // Exports mission-grouped Trophy Room summary text for a persisted hunter.
    std::optional<std::string> exportHunterTrophyMissionSummaryText(
        std::string_view hunterName,
        std::string_view heading = "Trophy Mission Summary") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return exportTrophySummaryTextFor(*state, TrophyGroupKind::Mission, heading);
    }

    // Exports mission-grouped Trophy Room summary text for a backup snapshot.
    std::optional<std::string> exportProfileBackupTrophyMissionSummaryText(
        std::string_view snapshotName,
        std::string_view heading = "Backup Trophy Mission Summary") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return exportTrophySummaryTextFor(*state, TrophyGroupKind::Mission, heading);
    }

    // Exports sex-grouped Trophy Room summary text for the active profile.
    std::optional<std::string> exportActiveTrophySexSummaryText(
        std::string_view heading = "Trophy Sex Summary") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        return exportTrophySummaryTextFor(*flow_.activeProfile(), TrophyGroupKind::Sex, heading);
    }

    // Exports sex-grouped Trophy Room summary text for a persisted hunter.
    std::optional<std::string> exportHunterTrophySexSummaryText(
        std::string_view hunterName,
        std::string_view heading = "Trophy Sex Summary") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return exportTrophySummaryTextFor(*state, TrophyGroupKind::Sex, heading);
    }

    // Exports sex-grouped Trophy Room summary text for a backup snapshot.
    std::optional<std::string> exportProfileBackupTrophySexSummaryText(
        std::string_view snapshotName,
        std::string_view heading = "Backup Trophy Sex Summary") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return exportTrophySummaryTextFor(*state, TrophyGroupKind::Sex, heading);
    }

    // Owning bucket summary snapshots (species/zone/mission/sex) for active,
    // persisted hunter, and backup snapshot profiles.
    std::optional<std::vector<TrophyBucketSnapshot>> activeTrophySpeciesSummaries() const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return collectTrophyBucketSnapshotsFor(*flow_.activeProfile(), TrophyGroupKind::Species);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> hunterTrophySpeciesSummaries(
        std::string_view hunterName) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return collectTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Species);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> profileBackupTrophySpeciesSummaries(
        std::string_view snapshotName) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return collectTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Species);
    }

    std::optional<std::vector<TrophyBucketSnapshot>> activeTrophyZoneSummaries() const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return collectTrophyBucketSnapshotsFor(*flow_.activeProfile(), TrophyGroupKind::Zone);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> hunterTrophyZoneSummaries(
        std::string_view hunterName) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return collectTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Zone);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> profileBackupTrophyZoneSummaries(
        std::string_view snapshotName) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return collectTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Zone);
    }

    std::optional<std::vector<TrophyBucketSnapshot>> activeTrophyMissionSummaries() const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return collectTrophyBucketSnapshotsFor(*flow_.activeProfile(), TrophyGroupKind::Mission);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> hunterTrophyMissionSummaries(
        std::string_view hunterName) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return collectTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Mission);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> profileBackupTrophyMissionSummaries(
        std::string_view snapshotName) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return collectTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Mission);
    }

    std::optional<std::vector<TrophyBucketSnapshot>> activeTrophySexSummaries() const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return collectTrophyBucketSnapshotsFor(*flow_.activeProfile(), TrophyGroupKind::Sex);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> hunterTrophySexSummaries(
        std::string_view hunterName) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return collectTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Sex);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> profileBackupTrophySexSummaries(
        std::string_view snapshotName) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return collectTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Sex);
    }

    // Case-insensitive bucket snapshot lookups (species/zone/mission/sex).
    std::optional<TrophyBucketSnapshot> findActiveTrophySpeciesSummary(
        std::string_view query) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return findTrophyBucketSnapshotFor(*flow_.activeProfile(), TrophyGroupKind::Species, query);
    }
    std::optional<TrophyBucketSnapshot> findHunterTrophySpeciesSummary(
        std::string_view hunterName,
        std::string_view query) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return findTrophyBucketSnapshotFor(*state, TrophyGroupKind::Species, query);
    }
    std::optional<TrophyBucketSnapshot> findProfileBackupTrophySpeciesSummary(
        std::string_view snapshotName,
        std::string_view query) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return findTrophyBucketSnapshotFor(*state, TrophyGroupKind::Species, query);
    }

    std::optional<TrophyBucketSnapshot> findActiveTrophyZoneSummary(
        std::string_view query) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return findTrophyBucketSnapshotFor(*flow_.activeProfile(), TrophyGroupKind::Zone, query);
    }
    std::optional<TrophyBucketSnapshot> findHunterTrophyZoneSummary(
        std::string_view hunterName,
        std::string_view query) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return findTrophyBucketSnapshotFor(*state, TrophyGroupKind::Zone, query);
    }
    std::optional<TrophyBucketSnapshot> findProfileBackupTrophyZoneSummary(
        std::string_view snapshotName,
        std::string_view query) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return findTrophyBucketSnapshotFor(*state, TrophyGroupKind::Zone, query);
    }

    std::optional<TrophyBucketSnapshot> findActiveTrophyMissionSummary(
        std::string_view query) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return findTrophyBucketSnapshotFor(*flow_.activeProfile(), TrophyGroupKind::Mission, query);
    }
    std::optional<TrophyBucketSnapshot> findHunterTrophyMissionSummary(
        std::string_view hunterName,
        std::string_view query) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return findTrophyBucketSnapshotFor(*state, TrophyGroupKind::Mission, query);
    }
    std::optional<TrophyBucketSnapshot> findProfileBackupTrophyMissionSummary(
        std::string_view snapshotName,
        std::string_view query) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return findTrophyBucketSnapshotFor(*state, TrophyGroupKind::Mission, query);
    }

    std::optional<TrophyBucketSnapshot> findActiveTrophySexSummary(
        std::string_view query) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return findTrophyBucketSnapshotFor(*flow_.activeProfile(), TrophyGroupKind::Sex, query);
    }
    std::optional<TrophyBucketSnapshot> findHunterTrophySexSummary(
        std::string_view hunterName,
        std::string_view query) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return findTrophyBucketSnapshotFor(*state, TrophyGroupKind::Sex, query);
    }
    std::optional<TrophyBucketSnapshot> findProfileBackupTrophySexSummary(
        std::string_view snapshotName,
        std::string_view query) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return findTrophyBucketSnapshotFor(*state, TrophyGroupKind::Sex, query);
    }

    // Ranked (sorted) owning Trophy Room bucket snapshot helpers with
    // deterministic key tie-breaking.
    std::optional<std::vector<TrophyBucketSnapshot>> rankedActiveTrophySpeciesSummaries(
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return collectRankedTrophyBucketSnapshotsFor(*flow_.activeProfile(),
                                                     TrophyGroupKind::Species, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> rankedHunterTrophySpeciesSummaries(
        std::string_view hunterName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return collectRankedTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Species, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> rankedProfileBackupTrophySpeciesSummaries(
        std::string_view snapshotName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return collectRankedTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Species, order);
    }

    std::optional<std::vector<TrophyBucketSnapshot>> rankedActiveTrophyZoneSummaries(
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return collectRankedTrophyBucketSnapshotsFor(*flow_.activeProfile(),
                                                     TrophyGroupKind::Zone, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> rankedHunterTrophyZoneSummaries(
        std::string_view hunterName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return collectRankedTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Zone, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> rankedProfileBackupTrophyZoneSummaries(
        std::string_view snapshotName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return collectRankedTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Zone, order);
    }

    std::optional<std::vector<TrophyBucketSnapshot>> rankedActiveTrophyMissionSummaries(
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return collectRankedTrophyBucketSnapshotsFor(*flow_.activeProfile(),
                                                     TrophyGroupKind::Mission, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> rankedHunterTrophyMissionSummaries(
        std::string_view hunterName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return collectRankedTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Mission, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> rankedProfileBackupTrophyMissionSummaries(
        std::string_view snapshotName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return collectRankedTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Mission, order);
    }

    std::optional<std::vector<TrophyBucketSnapshot>> rankedActiveTrophySexSummaries(
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return collectRankedTrophyBucketSnapshotsFor(*flow_.activeProfile(),
                                                     TrophyGroupKind::Sex, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> rankedHunterTrophySexSummaries(
        std::string_view hunterName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return collectRankedTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Sex, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> rankedProfileBackupTrophySexSummaries(
        std::string_view snapshotName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return collectRankedTrophyBucketSnapshotsFor(*state, TrophyGroupKind::Sex, order);
    }

    // Top owning Trophy Room bucket snapshot helpers.
    std::optional<TrophyBucketSnapshot> topActiveTrophySpeciesSummary(
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return topTrophyBucketSnapshotFor(*flow_.activeProfile(), TrophyGroupKind::Species, order);
    }
    std::optional<TrophyBucketSnapshot> topHunterTrophySpeciesSummary(
        std::string_view hunterName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return topTrophyBucketSnapshotFor(*state, TrophyGroupKind::Species, order);
    }
    std::optional<TrophyBucketSnapshot> topProfileBackupTrophySpeciesSummary(
        std::string_view snapshotName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return topTrophyBucketSnapshotFor(*state, TrophyGroupKind::Species, order);
    }

    std::optional<TrophyBucketSnapshot> topActiveTrophyZoneSummary(
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return topTrophyBucketSnapshotFor(*flow_.activeProfile(), TrophyGroupKind::Zone, order);
    }
    std::optional<TrophyBucketSnapshot> topHunterTrophyZoneSummary(
        std::string_view hunterName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return topTrophyBucketSnapshotFor(*state, TrophyGroupKind::Zone, order);
    }
    std::optional<TrophyBucketSnapshot> topProfileBackupTrophyZoneSummary(
        std::string_view snapshotName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return topTrophyBucketSnapshotFor(*state, TrophyGroupKind::Zone, order);
    }

    std::optional<TrophyBucketSnapshot> topActiveTrophyMissionSummary(
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return topTrophyBucketSnapshotFor(*flow_.activeProfile(), TrophyGroupKind::Mission, order);
    }
    std::optional<TrophyBucketSnapshot> topHunterTrophyMissionSummary(
        std::string_view hunterName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return topTrophyBucketSnapshotFor(*state, TrophyGroupKind::Mission, order);
    }
    std::optional<TrophyBucketSnapshot> topProfileBackupTrophyMissionSummary(
        std::string_view snapshotName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return topTrophyBucketSnapshotFor(*state, TrophyGroupKind::Mission, order);
    }

    std::optional<TrophyBucketSnapshot> topActiveTrophySexSummary(
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return topTrophyBucketSnapshotFor(*flow_.activeProfile(), TrophyGroupKind::Sex, order);
    }
    std::optional<TrophyBucketSnapshot> topHunterTrophySexSummary(
        std::string_view hunterName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return topTrophyBucketSnapshotFor(*state, TrophyGroupKind::Sex, order);
    }
    std::optional<TrophyBucketSnapshot> topProfileBackupTrophySexSummary(
        std::string_view snapshotName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return topTrophyBucketSnapshotFor(*state, TrophyGroupKind::Sex, order);
    }

    // Top-N owning Trophy Room bucket snapshot helpers.
    std::optional<std::vector<TrophyBucketSnapshot>> topActiveTrophySpeciesSummaries(
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return collectTopTrophyBucketSnapshotsFor(
            *flow_.activeProfile(), TrophyGroupKind::Species, maxCount, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> topHunterTrophySpeciesSummaries(
        std::string_view hunterName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return collectTopTrophyBucketSnapshotsFor(
            *state, TrophyGroupKind::Species, maxCount, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> topProfileBackupTrophySpeciesSummaries(
        std::string_view snapshotName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return collectTopTrophyBucketSnapshotsFor(
            *state, TrophyGroupKind::Species, maxCount, order);
    }

    std::optional<std::vector<TrophyBucketSnapshot>> topActiveTrophyZoneSummaries(
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return collectTopTrophyBucketSnapshotsFor(
            *flow_.activeProfile(), TrophyGroupKind::Zone, maxCount, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> topHunterTrophyZoneSummaries(
        std::string_view hunterName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return collectTopTrophyBucketSnapshotsFor(
            *state, TrophyGroupKind::Zone, maxCount, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> topProfileBackupTrophyZoneSummaries(
        std::string_view snapshotName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return collectTopTrophyBucketSnapshotsFor(
            *state, TrophyGroupKind::Zone, maxCount, order);
    }

    std::optional<std::vector<TrophyBucketSnapshot>> topActiveTrophyMissionSummaries(
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return collectTopTrophyBucketSnapshotsFor(
            *flow_.activeProfile(), TrophyGroupKind::Mission, maxCount, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> topHunterTrophyMissionSummaries(
        std::string_view hunterName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return collectTopTrophyBucketSnapshotsFor(
            *state, TrophyGroupKind::Mission, maxCount, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> topProfileBackupTrophyMissionSummaries(
        std::string_view snapshotName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return collectTopTrophyBucketSnapshotsFor(
            *state, TrophyGroupKind::Mission, maxCount, order);
    }

    std::optional<std::vector<TrophyBucketSnapshot>> topActiveTrophySexSummaries(
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return collectTopTrophyBucketSnapshotsFor(
            *flow_.activeProfile(), TrophyGroupKind::Sex, maxCount, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> topHunterTrophySexSummaries(
        std::string_view hunterName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return collectTopTrophyBucketSnapshotsFor(
            *state, TrophyGroupKind::Sex, maxCount, order);
    }
    std::optional<std::vector<TrophyBucketSnapshot>> topProfileBackupTrophySexSummaries(
        std::string_view snapshotName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return collectTopTrophyBucketSnapshotsFor(
            *state, TrophyGroupKind::Sex, maxCount, order);
    }

    // Ranked Trophy Room bucket summary text export helpers.
    std::optional<std::string> exportRankedActiveTrophySpeciesSummaryText(
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return exportRankedTrophySummaryTextFor(
            *flow_.activeProfile(), TrophyGroupKind::Species, order, heading);
    }
    std::optional<std::string> exportRankedHunterTrophySpeciesSummaryText(
        std::string_view hunterName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return exportRankedTrophySummaryTextFor(*state, TrophyGroupKind::Species, order, heading);
    }
    std::optional<std::string> exportRankedProfileBackupTrophySpeciesSummaryText(
        std::string_view snapshotName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return exportRankedTrophySummaryTextFor(*state, TrophyGroupKind::Species, order, heading);
    }

    std::optional<std::string> exportRankedActiveTrophyZoneSummaryText(
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return exportRankedTrophySummaryTextFor(
            *flow_.activeProfile(), TrophyGroupKind::Zone, order, heading);
    }
    std::optional<std::string> exportRankedHunterTrophyZoneSummaryText(
        std::string_view hunterName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return exportRankedTrophySummaryTextFor(*state, TrophyGroupKind::Zone, order, heading);
    }
    std::optional<std::string> exportRankedProfileBackupTrophyZoneSummaryText(
        std::string_view snapshotName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return exportRankedTrophySummaryTextFor(*state, TrophyGroupKind::Zone, order, heading);
    }

    std::optional<std::string> exportRankedActiveTrophyMissionSummaryText(
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return exportRankedTrophySummaryTextFor(
            *flow_.activeProfile(), TrophyGroupKind::Mission, order, heading);
    }
    std::optional<std::string> exportRankedHunterTrophyMissionSummaryText(
        std::string_view hunterName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return exportRankedTrophySummaryTextFor(*state, TrophyGroupKind::Mission, order, heading);
    }
    std::optional<std::string> exportRankedProfileBackupTrophyMissionSummaryText(
        std::string_view snapshotName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return exportRankedTrophySummaryTextFor(*state, TrophyGroupKind::Mission, order, heading);
    }

    std::optional<std::string> exportRankedActiveTrophySexSummaryText(
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return exportRankedTrophySummaryTextFor(
            *flow_.activeProfile(), TrophyGroupKind::Sex, order, heading);
    }
    std::optional<std::string> exportRankedHunterTrophySexSummaryText(
        std::string_view hunterName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return exportRankedTrophySummaryTextFor(*state, TrophyGroupKind::Sex, order, heading);
    }
    std::optional<std::string> exportRankedProfileBackupTrophySexSummaryText(
        std::string_view snapshotName,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return exportRankedTrophySummaryTextFor(*state, TrophyGroupKind::Sex, order, heading);
    }

    // Top-N Trophy Room bucket summary text export helpers.
    std::optional<std::string> exportTopActiveTrophySpeciesSummaryText(
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return exportTopTrophySummaryTextFor(
            *flow_.activeProfile(), TrophyGroupKind::Species, maxCount, order, heading);
    }
    std::optional<std::string> exportTopHunterTrophySpeciesSummaryText(
        std::string_view hunterName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return exportTopTrophySummaryTextFor(
            *state, TrophyGroupKind::Species, maxCount, order, heading);
    }
    std::optional<std::string> exportTopProfileBackupTrophySpeciesSummaryText(
        std::string_view snapshotName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return exportTopTrophySummaryTextFor(
            *state, TrophyGroupKind::Species, maxCount, order, heading);
    }

    std::optional<std::string> exportTopActiveTrophyZoneSummaryText(
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return exportTopTrophySummaryTextFor(
            *flow_.activeProfile(), TrophyGroupKind::Zone, maxCount, order, heading);
    }
    std::optional<std::string> exportTopHunterTrophyZoneSummaryText(
        std::string_view hunterName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return exportTopTrophySummaryTextFor(
            *state, TrophyGroupKind::Zone, maxCount, order, heading);
    }
    std::optional<std::string> exportTopProfileBackupTrophyZoneSummaryText(
        std::string_view snapshotName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return exportTopTrophySummaryTextFor(
            *state, TrophyGroupKind::Zone, maxCount, order, heading);
    }

    std::optional<std::string> exportTopActiveTrophyMissionSummaryText(
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return exportTopTrophySummaryTextFor(
            *flow_.activeProfile(), TrophyGroupKind::Mission, maxCount, order, heading);
    }
    std::optional<std::string> exportTopHunterTrophyMissionSummaryText(
        std::string_view hunterName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return exportTopTrophySummaryTextFor(
            *state, TrophyGroupKind::Mission, maxCount, order, heading);
    }
    std::optional<std::string> exportTopProfileBackupTrophyMissionSummaryText(
        std::string_view snapshotName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return exportTopTrophySummaryTextFor(
            *state, TrophyGroupKind::Mission, maxCount, order, heading);
    }

    std::optional<std::string> exportTopActiveTrophySexSummaryText(
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        if (!flow_.activeProfile().has_value()) return std::nullopt;
        return exportTopTrophySummaryTextFor(
            *flow_.activeProfile(), TrophyGroupKind::Sex, maxCount, order, heading);
    }
    std::optional<std::string> exportTopHunterTrophySexSummaryText(
        std::string_view hunterName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) return std::nullopt;
        return exportTopTrophySummaryTextFor(
            *state, TrophyGroupKind::Sex, maxCount, order, heading);
    }
    std::optional<std::string> exportTopProfileBackupTrophySexSummaryText(
        std::string_view snapshotName,
        std::size_t maxCount,
        TrophyBucketSortOrder order = TrophyBucketSortOrder::CountDescending,
        std::string_view heading = {}) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) return std::nullopt;
        return exportTopTrophySummaryTextFor(
            *state, TrophyGroupKind::Sex, maxCount, order, heading);
    }

    // Returns aggregate Trophy Room weight stats for the active in-memory
    // profile, or std::nullopt if no active profile is loaded.
    std::optional<TrophyWeightStats> activeTrophyWeightStats() const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        return TrophyRoomGallery::build(flow_.activeProfile()->trophies).weightStats();
    }

    // Loads a persisted hunter profile without mutating active state and
    // returns its aggregate Trophy Room weight stats.
    std::optional<TrophyWeightStats> hunterTrophyWeightStats(std::string_view hunterName) const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return TrophyRoomGallery::build(state->trophies).weightStats();
    }

    // Loads a persisted profile backup snapshot without mutating active state
    // and returns its aggregate Trophy Room weight stats.
    std::optional<TrophyWeightStats> profileBackupTrophyWeightStats(
        std::string_view snapshotName) const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return TrophyRoomGallery::build(state->trophies).weightStats();
    }

    // Builds a Trophy Room weight summary view model (overall + per-species
    // total/avg/min/max weight) for the active in-memory profile.
    std::optional<ScreenViewModel> buildActiveTrophyWeightSummaryViewModel(
        std::string_view title = "Trophy Weight Summary") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const auto& active = *flow_.activeProfile();
        return buildTrophyWeightSummaryViewModelFor(
            active, "active_trophy_weight_summary", title, "Hunter: ", active.name);
    }

    // Builds a Trophy Room weight summary view model for a persisted hunter
    // profile without mutating active state.
    std::optional<ScreenViewModel> buildHunterTrophyWeightSummaryViewModel(
        std::string_view hunterName,
        std::string_view title = "Trophy Weight Summary") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyWeightSummaryViewModelFor(
            *state, "profile_trophy_weight_summary", title, "Hunter: ", state->name);
    }

    // Builds a Trophy Room weight summary view model for a persisted profile
    // backup snapshot without mutating active state.
    std::optional<ScreenViewModel> buildProfileBackupTrophyWeightSummaryViewModel(
        std::string_view snapshotName,
        std::string_view title = "Backup Trophy Weight Summary") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyWeightSummaryViewModelFor(
            *state, "profile_backup_trophy_weight_summary", title, "Snapshot: ", snapshotName);
    }

    // Builds a Trophy Room overview view model (counts + heaviest /
    // lightest trophy) for the active in-memory profile. Returns std::nullopt
    // if no active profile is loaded.
    std::optional<ScreenViewModel> buildActiveTrophyOverviewViewModel(
        std::string_view title = "Trophy Room Overview") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const auto& active = *flow_.activeProfile();
        return buildTrophyOverviewViewModelFor(
            active, "active_trophy_overview", title, "Hunter: ", active.name);
    }

    // Builds a high-level Trophy Room overview view model for a persisted
    // hunter profile without mutating active state.
    std::optional<ScreenViewModel> buildHunterTrophyOverviewViewModel(
        std::string_view hunterName,
        std::string_view title = "Trophy Room Overview") const {
        const auto state = loadProfileState(hunterName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyOverviewViewModelFor(
            *state, "profile_trophy_overview", title, "Hunter: ", state->name);
    }

    // Builds a high-level Trophy Room overview view model for a persisted
    // profile backup snapshot without mutating active state.
    std::optional<ScreenViewModel> buildProfileBackupTrophyOverviewViewModel(
        std::string_view snapshotName,
        std::string_view title = "Backup Trophy Room Overview") const {
        const auto state = loadProfileBackupState(snapshotName);
        if (!state.has_value()) {
            return std::nullopt;
        }
        return buildTrophyOverviewViewModelFor(
            *state, "profile_backup_trophy_overview", title, "Snapshot: ", snapshotName);
    }

    const DinopediaCard* inspectDinopediaSpecies(std::string_view speciesName) const noexcept {
        const std::string_view trimmed = trimAscii(speciesName);
        if (!dinopedia_ || trimmed.empty()) {
            return nullptr;
        }
        return dinopedia_->find(trimmed);
    }

    // Load last_hunter from config.cfg inside the sandbox, if present.
    bool loadLastHunter() {
        return loadLastHunterImpl(false).ok;
    }

    TransitionResult createHunter(std::string_view hunterName, bool selectAndSave = true) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedName = trimAscii(hunterName);
        if (trimmedName.empty()) {
            return failAndTrace(cur, cur, "create", trimmedName, "hunter name must not be empty");
        }
        try {
            profile::SandboxRoot::validateComponent(trimmedName);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "create", trimmedName, ex.what());
        }

        HunterProfileState state;
        state.name = std::string(trimmedName);
        state.credits = 0;
        // Original Primal Prey gives a new hunter the free ($0) Tranq Pistol in inventory,
        // but nothing is equipped: the player must select/buy a weapon in Loadout.
        state.ownedWeapons.insert("TrankProj");
        state.equippedWeaponId.clear();
        state.equippedWeaponIds.clear();
        try {
            if (selectAndSave) {
                profile::saveProfileState(store_, state, true);
                const TransitionResult res = flow_.selectProfile(std::move(state));
                if (!res.ok) {
                    return failAndTrace(cur, flow_.currentScreen(), "create", trimmedName,
                                        res.error);
                }
                lastStatus_ = "Created hunter " + std::string(trimmedName);
                recordTrace(cur, flow_.currentScreen(), "create", trimmedName, true, lastStatus_);
                return res;
            }
            profile::saveProfileState(store_, state, false);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, flow_.currentScreen(), "create", trimmedName, ex.what());
        }
        lastStatus_ = "Created hunter " + std::string(trimmedName);
        recordTrace(cur, flow_.currentScreen(), "create", trimmedName, true, lastStatus_);
        return TransitionResult::success();
    }

    TransitionResult selectHunter(std::string_view hunterName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedName = trimAscii(hunterName);
        if (trimmedName.empty()) {
            return failAndTrace(cur, cur, "select_profile", trimmedName,
                                "hunter name must not be empty");
        }
        try {
            profile::SandboxRoot::validateComponent(trimmedName);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "select_profile", trimmedName, ex.what());
        }
        std::optional<HunterProfileState> loaded;
        try {
            loaded = profile::loadProfileState(store_, trimmedName);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "select_profile", trimmedName, ex.what());
        }
        if (!loaded.has_value()) {
            return failAndTrace(cur, cur, "select_profile", trimmedName,
                                "profile not found: " + std::string(trimmedName));
        }
        try {
            profile::GameConfig cfg = store_.loadConfig();
            cfg.setLastHunter(trimmedName);
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "select_profile", trimmedName, ex.what());
        }
        pendingDeleteHunter_.reset();
        const TransitionResult res = flow_.selectProfile(std::move(*loaded));
        if (!res.ok) {
            return failAndTrace(cur, flow_.currentScreen(), "select_profile", trimmedName,
                                res.error);
        }
        lastStatus_ = "Selected hunter " + std::string(trimmedName);
        recordTrace(cur, flow_.currentScreen(), "select_profile", trimmedName, true, lastStatus_);
        return res;
    }

    // Two-step delete confirmation mirroring screens.scr:confirmdeletehunter (0x005F1200).
    TransitionResult requestDeleteHunter(std::string_view hunterName) {
        const ScreenId cur = flow_.currentScreen();
        std::string_view effectiveName = hunterName;
        if (effectiveName.empty()) {
            if (!flow_.activeProfile().has_value()) {
                return failAndTrace(cur, cur, "delete", hunterName, "no hunter selected to delete");
            }
            effectiveName = flow_.activeProfile()->name;
        } else {
            effectiveName = trimAscii(effectiveName);
            if (effectiveName.empty()) {
                return failAndTrace(cur, cur, "delete", effectiveName, "hunter name must not be empty");
            }
        }
        try {
            profile::SandboxRoot::validateComponent(effectiveName);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "delete", effectiveName, ex.what());
        }
        pendingDeleteHunter_ = std::string(effectiveName);
        lastStatus_ = "Confirm delete hunter: " + *pendingDeleteHunter_;
        recordTrace(cur, cur, "delete", *pendingDeleteHunter_, true, lastStatus_);
        return TransitionResult::success();
    }

    void cancelDeleteHunter() {
        const ScreenId cur = flow_.currentScreen();
        pendingDeleteHunter_.reset();
        lastStatus_ = "Cancelled delete hunter";
        recordTrace(cur, cur, "cancel_delete", {}, true, lastStatus_);
    }

    TransitionResult confirmDeleteHunter() {
        const ScreenId cur = flow_.currentScreen();
        if (!pendingDeleteHunter_.has_value()) {
            return failAndTrace(cur, cur, "confirm_delete", {}, "no delete confirmation pending");
        }
        const std::string target = *pendingDeleteHunter_;
        pendingDeleteHunter_.reset();
        const bool matchesActive = flow_.activeProfile().has_value() &&
                                   isSameProfileOnDisk(flow_.activeProfile()->name, target);

        // Pre-load and pre-validate config.cfg before deleting the profile directory
        // so a corrupt config.cfg (or directory squatting at config.cfg) cannot leave
        // the profile deleted with stale last_hunter or cleared active profile state.
        std::optional<std::string> updatedConfigText;
        std::optional<std::filesystem::path> configPath;
        try {
            profile::GameConfig cfg = store_.loadConfig();
            if (isSameProfileOnDisk(cfg.lastHunter(), target)) {
                cfg.setLastHunter("");
                updatedConfigText = profile::serializeSaveScript(cfg.script);
                configPath = store_.root().resolveChild(profile::kConfigFileName);
                profile::detail::requireWriteTargetNotDirectory(*configPath);
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "confirm_delete", target, ex.what());
        }

        bool removed = false;
        try {
            removed = store_.deleteProfile(target);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, flow_.currentScreen(), "confirm_delete", target, ex.what());
        }
        if (!removed) {
            return failAndTrace(cur, cur, "confirm_delete", target,
                                "profile not found to delete: " + target);
        }

        if (matchesActive) {
            flow_.clearProfile();
        }
        if (updatedConfigText.has_value()) {
            try {
                store_.root().writeTextFileAtomic(*configPath, *updatedConfigText);
            } catch (const std::exception& ex) {
                return failAndTrace(cur, flow_.currentScreen(), "confirm_delete", target,
                                    "deleted profile '" + target +
                                        "', but failed to update config.cfg: " + ex.what());
            }
        }
        lastStatus_ = "Deleted hunter " + target;
        recordTrace(cur, flow_.currentScreen(), "confirm_delete", target, true, lastStatus_);
        return TransitionResult::success();
    }

    // Copies a hunter profile inside the sandbox after validating both names and
    // source save artifacts. Updates hunter_name in the copied DinoPrefs.txt if present.
    TransitionResult copyHunter(std::string_view sourceName, std::string_view destName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedSource = trimAscii(sourceName);
        const std::string_view trimmedDest = trimAscii(destName);
        if (trimmedSource.empty()) {
            return failAndTrace(cur, cur, "copy_hunter", trimmedSource,
                                "source hunter name must not be empty");
        }
        if (trimmedDest.empty()) {
            return failAndTrace(cur, cur, "copy_hunter", trimmedDest,
                                "destination hunter name must not be empty");
        }
        try {
            profile::SandboxRoot::validateComponent(trimmedSource);
            profile::SandboxRoot::validateComponent(trimmedDest);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "copy_hunter", trimmedDest, ex.what());
        }
        bool copied = false;
        try {
            copied = store_.copyProfile(trimmedSource, trimmedDest);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "copy_hunter", trimmedDest, ex.what());
        }
        if (!copied) {
            return failAndTrace(cur, cur, "copy_hunter", trimmedSource,
                                "profile not found: " + std::string(trimmedSource));
        }
        lastStatus_ = "Copied hunter " + std::string(trimmedSource) + " to " +
                      std::string(trimmedDest);
        recordTrace(cur, cur, "copy_hunter", trimmedDest, true, lastStatus_);
        return TransitionResult::success();
    }

    // Renames a hunter profile inside the sandbox, updating hunter_name in DinoPrefs.txt,
    // config.cfg last_hunter, pending delete confirmation, and active profile state if matched.
    TransitionResult renameHunter(std::string_view oldName, std::string_view newName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedOld = trimAscii(oldName);
        const std::string_view trimmedNew = trimAscii(newName);
        if (trimmedOld.empty()) {
            return failAndTrace(cur, cur, "rename_hunter", trimmedOld,
                                "source hunter name must not be empty");
        }
        if (trimmedNew.empty()) {
            return failAndTrace(cur, cur, "rename_hunter", trimmedNew,
                                "destination hunter name must not be empty");
        }
        try {
            profile::SandboxRoot::validateComponent(trimmedOld);
            profile::SandboxRoot::validateComponent(trimmedNew);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "rename_hunter", trimmedNew, ex.what());
        }

        // Pre-load and pre-validate config.cfg before renaming the profile directory.
        const bool matchesActive = flow_.activeProfile().has_value() &&
                                   isSameProfileOnDisk(flow_.activeProfile()->name, trimmedOld);
        const bool matchesPendingDelete = pendingDeleteHunter_.has_value() &&
                                          isSameProfileOnDisk(*pendingDeleteHunter_, trimmedOld);
        std::optional<std::string> updatedConfigText;
        std::optional<std::filesystem::path> configPath;
        if (trimmedOld != trimmedNew) {
            try {
                profile::GameConfig cfg = store_.loadConfig();
                if (isSameProfileOnDisk(cfg.lastHunter(), trimmedOld)) {
                    cfg.setLastHunter(trimmedNew);
                    updatedConfigText = profile::serializeSaveScript(cfg.script);
                    configPath = store_.root().resolveChild(profile::kConfigFileName);
                    profile::detail::requireWriteTargetNotDirectory(*configPath);
                }
            } catch (const std::exception& ex) {
                return failAndTrace(cur, cur, "rename_hunter", trimmedNew, ex.what());
            }
        }

        bool renamed = false;
        try {
            renamed = store_.renameProfile(trimmedOld, trimmedNew);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "rename_hunter", trimmedNew, ex.what());
        }
        if (!renamed) {
            return failAndTrace(cur, cur, "rename_hunter", trimmedOld,
                                "profile not found: " + std::string(trimmedOld));
        }

        if (matchesActive) {
            flow_.activeProfile()->name = std::string(trimmedNew);
        }
        if (matchesPendingDelete) {
            pendingDeleteHunter_ = std::string(trimmedNew);
        }
        if (updatedConfigText.has_value()) {
            try {
                store_.root().writeTextFileAtomic(*configPath, *updatedConfigText);
            } catch (const std::exception& ex) {
                return failAndTrace(cur, cur, "rename_hunter", trimmedNew,
                                    "renamed profile '" + std::string(trimmedOld) + "' to '" +
                                        std::string(trimmedNew) +
                                        "', but failed to update config.cfg: " + ex.what());
            }
        }
        lastStatus_ = "Renamed hunter " + std::string(trimmedOld) + " to " +
                      std::string(trimmedNew);
        recordTrace(cur, cur, "rename_hunter", trimmedNew, true, lastStatus_);
        return TransitionResult::success();
    }

    // Returns sorted summaries for all profiles inside the sandbox without throwing
    // on individual corrupt save files.
    std::vector<profile::ProfileSummary> listProfileSummaries() const {
        try {
            return profile::listProfileSummaries(store_);
        } catch (const std::exception&) {
            return {};
        }
    }

    // Returns sorted summaries for all profile backups inside profile_backups/
    // without throwing on individual corrupt snapshots.
    std::vector<profile::ProfileSummary> listProfileBackupSummaries() const {
        try {
            return profile::listProfileBackupSummaries(store_);
        } catch (const std::exception&) {
            return {};
        }
    }

    // Returns a summary for a single profile backup snapshot without throwing.
    std::optional<profile::ProfileSummary> loadProfileBackupSummary(
        std::string_view snapshotName) const {
        const std::string_view trimmedSnapshot = trimAscii(snapshotName);
        if (trimmedSnapshot.empty()) {
            return std::nullopt;
        }
        try {
            auto sum = profile::loadProfileBackupSummary(store_, trimmedSnapshot);
            if (!sum.exists) {
                return std::nullopt;
            }
            return sum;
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }

    // Returns a summary for a single hunter profile without throwing.
    // Returns std::nullopt if the hunter name is empty/invalid or the profile does not exist.
    std::optional<profile::ProfileSummary> loadProfileSummary(
        std::string_view hunterName) const {
        const std::string_view trimmedHunter = trimAscii(hunterName);
        if (trimmedHunter.empty()) {
            return std::nullopt;
        }
        try {
            auto sum = profile::loadProfileSummary(store_, trimmedHunter);
            if (!sum.exists) {
                return std::nullopt;
            }
            return sum;
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }

    // Loads the full HunterProfileState from a hunter profile without throwing.
    // Returns std::nullopt if the hunter name is empty/invalid, missing, or corrupt.
    std::optional<HunterProfileState> loadProfileState(
        std::string_view hunterName) const {
        const std::string_view trimmedHunter = trimAscii(hunterName);
        if (trimmedHunter.empty()) {
            return std::nullopt;
        }
        try {
            return profile::loadProfileState(store_, trimmedHunter);
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }

    // Loads the full HunterProfileState from a profile backup snapshot without throwing.
    // Returns std::nullopt if the snapshot name is empty/invalid, missing, or corrupt.
    std::optional<HunterProfileState> loadProfileBackupState(
        std::string_view snapshotName) const {
        const std::string_view trimmedSnapshot = trimAscii(snapshotName);
        if (trimmedSnapshot.empty()) {
            return std::nullopt;
        }
        try {
            return profile::loadProfileBackupState(store_, trimmedSnapshot);
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }

    // Builds a renderer-agnostic summary view model for a single profile backup snapshot.
    std::optional<ScreenViewModel> buildProfileBackupSummaryViewModel(
        std::string_view snapshotName) const {
        const auto sum = loadProfileBackupSummary(snapshotName);
        if (!sum.has_value()) {
            return std::nullopt;
        }
        return formatProfileSummaryViewModel(*sum, "profile_backup_summary");
    }

    // Builds a renderer-agnostic summary view model for a single hunter profile.
    // Returns std::nullopt if the hunter name is empty/invalid or the profile does not exist.
    std::optional<ScreenViewModel> buildProfileSummaryViewModel(
        std::string_view hunterName) const {
        const auto sum = loadProfileSummary(hunterName);
        if (!sum.has_value()) {
            return std::nullopt;
        }
        return formatProfileSummaryViewModel(*sum, "profile_summary");
    }

    // Builds a renderer-agnostic summary view model for the currently active hunter.
    // Returns std::nullopt when no profile is active. Uses the on-disk summary when
    // available (preserving file/marker presence) and otherwise falls back to the
    // in-memory active profile state.
    std::optional<ScreenViewModel> buildActiveProfileSummaryViewModel() const {
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return std::nullopt;
        }
        if (auto diskSum = loadProfileSummary(active->name); diskSum.has_value()) {
            return formatProfileSummaryViewModel(*diskSum, "profile_summary");
        }
        profile::ProfileSummary sum;
        sum.name = active->name;
        sum.exists = true;
        sum.valid = true;
        sum.credits = profile::detail::clampToInt32(active->credits);
        sum.totalEarned = profile::detail::clampToInt32(active->totalEarned);
        sum.unlockedEpisode = active->unlockedEpisode;
        sum.trophyCount = active->trophies.size();
        sum.completedMissionCount = active->completedMissions.size();
        sum.equippedWeaponId = active->equippedWeaponId;
        return formatProfileSummaryViewModel(sum, "profile_summary");
    }

    static ScreenViewModel formatProfileSummaryViewModel(
        const profile::ProfileSummary& sum,
        std::string_view screenKey) {
        ScreenViewModel vm;
        vm.screenId = ScreenId::ProfileSelect;
        const std::string_view trimmedKey = trimAscii(screenKey);
        vm.screenKey = !trimmedKey.empty() ? std::string(trimmedKey)
                                           : std::string("profile_summary");
        const std::string_view trimmedName = trimAscii(sum.name);
        vm.title = !trimmedName.empty() ? std::string(trimmedName) : std::string("Unknown");
        if (sum.valid) {
            vm.creditsBadge = formatCreditsBadge(sum.credits);
            vm.summaryLines.push_back("Episode: E" + std::to_string(sum.unlockedEpisode.baseEpisode) +
                                      "M" + std::to_string(sum.unlockedEpisode.subEpisode));
            vm.summaryLines.push_back("Total earned: $" + std::to_string(sum.totalEarned));
            vm.summaryLines.push_back("Trophies: " + std::to_string(sum.trophyCount));
            vm.summaryLines.push_back("Completed missions: " +
                                      std::to_string(sum.completedMissionCount));
            vm.summaryLines.push_back("Episode markers: " +
                                      std::to_string(sum.episodeMarkerCount));
            const std::string_view trimmedWeapon = trimAscii(sum.equippedWeaponId);
            if (!trimmedWeapon.empty()) {
                vm.summaryLines.push_back("Weapon: " + std::string(trimmedWeapon));
            }
        } else {
            const std::string_view trimmedError = trimAscii(sum.error);
            const std::string_view errorText =
                !trimmedError.empty() ? trimmedError : std::string_view("Invalid profile");
            vm.summaryLines.push_back("Status: Corrupt (" + std::string(errorText) + ")");
        }

        ScreenRow prefsRow;
        prefsRow.id = "DinoPrefs.txt";
        prefsRow.title = "DinoPrefs.txt";
        prefsRow.value = sum.hasDinoPrefs ? "Present" : "Missing";
        vm.rows.push_back(std::move(prefsRow));

        ScreenRow trophiesRow;
        trophiesRow.id = "trophies.txt";
        trophiesRow.title = "trophies.txt";
        trophiesRow.value = sum.hasTrophies ? "Present" : "Missing";
        vm.rows.push_back(std::move(trophiesRow));

        for (const auto& rawBase : sum.episodeMarkers) {
            const std::string_view base = trimAscii(rawBase);
            if (base.empty()) {
                continue;
            }
            ScreenRow markerRow;
            markerRow.id = std::string(base);
            markerRow.title = std::string(base);
            markerRow.value = "Present";
            vm.rows.push_back(std::move(markerRow));
        }

        return vm;
    }

    static ScreenRow formatProfileSummaryRow(const profile::ProfileSummary& sum,
                                             std::string_view badge,
                                             std::size_t& corruptCount) {
        const std::string_view trimmedName = trimAscii(sum.name);
        const std::string displayName =
            !trimmedName.empty() ? std::string(trimmedName) : std::string("Unknown");
        ScreenRow row;
        row.id = displayName;
        row.title = displayName;
        if (!sum.valid) {
            ++corruptCount;
            const std::string_view trimmedError = trimAscii(sum.error);
            const std::string_view errorText =
                !trimmedError.empty() ? trimmedError : std::string_view("Invalid profile");
            row.subtitle = "Corrupt: " + std::string(errorText);
            row.badge = "Corrupt";
        } else {
            row.subtitle = "E" + std::to_string(sum.unlockedEpisode.baseEpisode) +
                           "M" + std::to_string(sum.unlockedEpisode.subEpisode) +
                           " | " + formatCreditsBadge(sum.credits) +
                           " | Trophies: " + std::to_string(sum.trophyCount) +
                           " | Markers: " + std::to_string(sum.episodeMarkerCount);
            const std::string_view trimmedBadge = trimAscii(badge);
            if (!trimmedBadge.empty()) {
                row.badge = std::string(trimmedBadge);
            }
        }
        row.value = sum.hasDinoPrefs ? "OK" : "NoPrefs";
        return row;
    }

    // Builds a renderer-agnostic view model listing all sandbox profiles and their
    // career summary badges. Individual corrupt profiles are flagged without throwing.
    ScreenViewModel buildProfileSummariesViewModel(
        std::string_view title = "Hunter Profiles") const {
        ScreenViewModel vm;
        vm.screenId = ScreenId::ProfileSelect;
        vm.screenKey = "profile_summaries";
        const std::string_view trimmedTitle = trimAscii(title);
        vm.title = !trimmedTitle.empty() ? std::string(trimmedTitle)
                                         : std::string("Hunter Profiles");

        const std::string activeRaw =
            flow_.activeProfile().has_value() ? flow_.activeProfile()->name : std::string{};
        const std::string_view activeName = trimAscii(activeRaw);
        std::string lastRaw;
        try {
            lastRaw = store_.loadConfig().lastHunter();
        } catch (const std::exception&) {
            lastRaw.clear();
        }
        const std::string_view lastHunter = trimAscii(lastRaw);

        const auto summaries = listProfileSummaries();
        std::size_t corruptCount = 0;
        vm.rows.reserve(summaries.size());
        for (const auto& sum : summaries) {
            const std::string_view sumName = trimAscii(sum.name);
            std::string_view badge;
            if (!activeName.empty() && isSameProfileOnDisk(sumName, activeName)) {
                badge = "Active";
            } else if (!lastHunter.empty() && isSameProfileOnDisk(sumName, lastHunter)) {
                badge = "Last";
            }
            vm.rows.push_back(formatProfileSummaryRow(sum, badge, corruptCount));
        }

        vm.summaryLines.push_back("Profiles: " + std::to_string(summaries.size()));
        if (corruptCount > 0) {
            vm.summaryLines.push_back("Corrupt: " + std::to_string(corruptCount));
        }
        return vm;
    }

    // Lists sorted valid episode marker basenames (ep11.dat..ep43.dat) on disk
    // for the named hunter. Returns empty if blank, missing, or on error.
    std::vector<std::string> listHunterEpisodeMarkers(std::string_view hunterName) const {
        const std::string_view trimmed = trimAscii(hunterName);
        if (trimmed.empty()) {
            return {};
        }
        try {
            return store_.listProfileEpisodeMarkers(trimmed);
        } catch (const std::exception&) {
            return {};
        }
    }

    // Loads and parses an episode marker (ep<d1><d2>.dat) for the named hunter.
    // Returns std::nullopt if blank, missing, or corrupt.
    std::optional<pp::EpisodeMarker> loadHunterEpisodeMarker(std::string_view hunterName,
                                                             int firstDigit,
                                                             int secondDigit) const {
        const std::string_view trimmed = trimAscii(hunterName);
        if (trimmed.empty()) {
            return std::nullopt;
        }
        try {
            return store_.loadEpisodeMarker(trimmed, firstDigit, secondDigit);
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }

    // Builds a view model listing persisted episode marker files (ep*.dat) for
    // the named hunter. Returns std::nullopt if blank or the profile does not exist.
    std::optional<ScreenViewModel> buildHunterEpisodeMarkersViewModel(
        std::string_view hunterName,
        std::string_view title = "Episode Markers") const {
        const std::string_view trimmed = trimAscii(hunterName);
        if (trimmed.empty()) {
            return std::nullopt;
        }
        try {
            if (!store_.profileExists(trimmed)) {
                return std::nullopt;
            }
        } catch (const std::exception&) {
            return std::nullopt;
        }
        std::optional<EpisodeRank> unlocked;
        std::optional<std::int64_t> credits;
        if (const auto sum = loadProfileSummary(trimmed); sum.has_value() && sum->valid) {
            unlocked = sum->unlockedEpisode;
            credits = sum->credits;
        }
        return buildEpisodeMarkersViewModelFor(trimmed, "profile_episode_markers", title,
                                               unlocked, credits);
    }

    // Lists sorted valid episode marker basenames (ep11.dat..ep43.dat) inside
    // a profile backup snapshot. Returns empty if blank, missing, or on error.
    std::vector<std::string> listHunterBackupEpisodeMarkers(std::string_view snapshotName) const {
        const std::string_view trimmed = trimAscii(snapshotName);
        if (trimmed.empty()) {
            return {};
        }
        try {
            return store_.listProfileBackupEpisodeMarkers(trimmed);
        } catch (const std::exception&) {
            return {};
        }
    }

    // Loads and parses an episode marker (ep<d1><d2>.dat) from a profile backup
    // snapshot. Returns std::nullopt if blank, missing, or corrupt.
    std::optional<pp::EpisodeMarker> loadHunterBackupEpisodeMarker(std::string_view snapshotName,
                                                                   int firstDigit,
                                                                   int secondDigit) const {
        const std::string_view trimmed = trimAscii(snapshotName);
        if (trimmed.empty()) {
            return std::nullopt;
        }
        try {
            return store_.loadProfileBackupEpisodeMarker(trimmed, firstDigit, secondDigit);
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }

    // Builds a view model listing persisted episode marker files (ep*.dat) inside
    // a profile backup snapshot. Returns std::nullopt if blank or missing.
    std::optional<ScreenViewModel> buildProfileBackupEpisodeMarkersViewModel(
        std::string_view snapshotName,
        std::string_view title = "Backup Episode Markers") const {
        const std::string_view trimmed = trimAscii(snapshotName);
        if (trimmed.empty()) {
            return std::nullopt;
        }
        try {
            if (!store_.profileBackupExists(trimmed)) {
                return std::nullopt;
            }
        } catch (const std::exception&) {
            return std::nullopt;
        }
        std::optional<EpisodeRank> unlocked;
        std::optional<std::int64_t> credits;
        if (const auto sum = loadProfileBackupSummary(trimmed);
            sum.has_value() && sum->valid) {
            unlocked = sum->unlockedEpisode;
            credits = sum->credits;
        }
        return buildEpisodeMarkersViewModelFor(trimmed, "profile_backup_episode_markers",
                                               title, unlocked, credits, /*isBackup=*/true);
    }

    TransitionResult saveHunterEpisodeMarker(std::string_view hunterName,
                                             int firstDigit,
                                             int secondDigit,
                                             std::string_view token = "ABCDE") {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedHunter = trimAscii(hunterName);
        const std::string_view trimmedToken = trimAscii(token);
        if (trimmedHunter.empty()) {
            return failAndTrace(cur, cur, "save_episode_marker", trimmedHunter,
                                "hunter name must not be empty");
        }
        const std::string target =
            std::string(trimmedHunter) + ":" + std::to_string(firstDigit) +
            std::to_string(secondDigit) + "=" + std::string(trimmedToken);
        try {
            if (!store_.profileExists(trimmedHunter)) {
                return failAndTrace(cur, cur, "save_episode_marker", target,
                                    "hunter profile not found: " + std::string(trimmedHunter));
            }
            pp::EpisodeMarker marker;
            marker.firstDigit = firstDigit;
            marker.secondDigit = secondDigit;
            marker.token = std::string(trimmedToken);
            store_.saveEpisodeMarker(trimmedHunter, marker);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "save_episode_marker", target, ex.what());
        }
        lastStatus_ = "Saved episode marker " + target;
        recordTrace(cur, cur, "save_episode_marker", target, true, lastStatus_);
        return TransitionResult::success();
    }

    TransitionResult deleteHunterEpisodeMarker(std::string_view hunterName,
                                               int firstDigit,
                                               int secondDigit) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmed = trimAscii(hunterName);
        if (trimmed.empty()) {
            return failAndTrace(cur, cur, "delete_episode_marker", trimmed,
                                "hunter name must not be empty");
        }
        const std::string target =
            std::string(trimmed) + ":" + std::to_string(firstDigit) + std::to_string(secondDigit);
        bool removed = false;
        try {
            if (!store_.profileExists(trimmed)) {
                return failAndTrace(cur, cur, "delete_episode_marker", target,
                                    "hunter profile not found: " + std::string(trimmed));
            }
            removed = store_.deleteProfileEpisodeMarker(trimmed, firstDigit, secondDigit);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "delete_episode_marker", target, ex.what());
        }
        if (!removed) {
            return failAndTrace(cur, cur, "delete_episode_marker", target,
                                "episode marker not found: " + target);
        }
        lastStatus_ = "Deleted episode marker " + target;
        recordTrace(cur, cur, "delete_episode_marker", target, true, lastStatus_);
        return TransitionResult::success();
    }

    TransitionResult clearHunterEpisodeMarkers(std::string_view hunterName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmed = trimAscii(hunterName);
        if (trimmed.empty()) {
            return failAndTrace(cur, cur, "clear_episode_markers", trimmed,
                                "hunter name must not be empty");
        }
        std::size_t removed = 0;
        try {
            if (!store_.profileExists(trimmed)) {
                return failAndTrace(cur, cur, "clear_episode_markers", trimmed,
                                    "hunter profile not found: " + std::string(trimmed));
            }
            removed = store_.clearProfileEpisodeMarkers(trimmed);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "clear_episode_markers", trimmed, ex.what());
        }
        lastStatus_ = "Cleared " + std::to_string(removed) + " episode marker(s) for " +
                      std::string(trimmed);
        recordTrace(cur, cur, "clear_episode_markers", trimmed, true, lastStatus_);
        return TransitionResult::success();
    }

    TransitionResult backupHunter(std::string_view hunterName,
                                  std::string_view snapshotName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedHunter = trimAscii(hunterName);
        const std::string_view trimmedSnapshot = trimAscii(snapshotName);
        if (trimmedHunter.empty() || trimmedSnapshot.empty()) {
            return failAndTrace(cur, cur, "backup_hunter", trimmedSnapshot,
                                "hunter name and snapshot name must not be empty");
        }
        const std::string tracePayload =
            std::string(trimmedHunter) + "=" + std::string(trimmedSnapshot);
        try {
            if (!store_.backupProfile(trimmedHunter, trimmedSnapshot)) {
                return failAndTrace(cur, cur, "backup_hunter", tracePayload,
                                    "hunter profile not found: " + std::string(trimmedHunter));
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "backup_hunter", tracePayload, ex.what());
        }
        lastStatus_ = "Backed up hunter " + std::string(trimmedHunter) +
                      " to snapshot " + std::string(trimmedSnapshot);
        recordTrace(cur, cur, "backup_hunter", tracePayload, true, lastStatus_);
        return TransitionResult::success();
    }

    TransitionResult restoreHunterBackup(std::string_view snapshotName,
                                         std::string_view targetHunterName,
                                         bool overwriteExisting = true) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedSnapshot = trimAscii(snapshotName);
        const std::string_view trimmedTarget = trimAscii(targetHunterName);
        if (trimmedSnapshot.empty() || trimmedTarget.empty()) {
            return failAndTrace(cur, cur, "restore_hunter_backup", trimmedSnapshot,
                                "snapshot name and target hunter name must not be empty");
        }
        const std::string tracePayload =
            std::string(trimmedSnapshot) + "=" + std::string(trimmedTarget);
        try {
            if (!store_.restoreProfileBackup(trimmedSnapshot, trimmedTarget, overwriteExisting)) {
                return failAndTrace(cur, cur, "restore_hunter_backup", tracePayload,
                                    "profile backup not found: " + std::string(trimmedSnapshot));
            }
            if (flow_.activeProfile().has_value() &&
                isSameProfileOnDisk(flow_.activeProfile()->name, trimmedTarget)) {
                if (auto reloaded = profile::loadProfileState(store_, trimmedTarget)) {
                    *flow_.activeProfile() = std::move(*reloaded);
                }
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "restore_hunter_backup", tracePayload, ex.what());
        }
        lastStatus_ = "Restored backup " + std::string(trimmedSnapshot) +
                      " to hunter " + std::string(trimmedTarget);
        recordTrace(cur, cur, "restore_hunter_backup", tracePayload, true, lastStatus_);
        return TransitionResult::success();
    }

    TransitionResult deleteHunterBackup(std::string_view snapshotName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmed = trimAscii(snapshotName);
        if (trimmed.empty()) {
            return failAndTrace(cur, cur, "delete_hunter_backup", trimmed,
                                "snapshot name must not be empty");
        }
        bool removed = false;
        try {
            removed = store_.deleteProfileBackup(trimmed);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "delete_hunter_backup", trimmed, ex.what());
        }
        if (!removed) {
            return failAndTrace(cur, cur, "delete_hunter_backup", trimmed,
                                "profile backup not found: " + std::string(trimmed));
        }
        lastStatus_ = "Deleted profile backup " + std::string(trimmed);
        recordTrace(cur, cur, "delete_hunter_backup", trimmed, true, lastStatus_);
        return TransitionResult::success();
    }

    TransitionResult copyHunterBackup(std::string_view sourceName,
                                      std::string_view destName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedSrc = trimAscii(sourceName);
        const std::string_view trimmedDest = trimAscii(destName);
        if (trimmedSrc.empty()) {
            return failAndTrace(cur, cur, "copy_hunter_backup", trimmedSrc,
                                "source snapshot name must not be empty");
        }
        if (trimmedDest.empty()) {
            return failAndTrace(cur, cur, "copy_hunter_backup", trimmedDest,
                                "destination snapshot name must not be empty");
        }
        const std::string tracePayload =
            std::string(trimmedSrc) + "=" + std::string(trimmedDest);
        bool copied = false;
        try {
            copied = store_.copyProfileBackup(trimmedSrc, trimmedDest);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "copy_hunter_backup", tracePayload, ex.what());
        }
        if (!copied) {
            return failAndTrace(cur, cur, "copy_hunter_backup", tracePayload,
                                "profile backup not found: " + std::string(trimmedSrc));
        }
        lastStatus_ = "Copied profile backup " + std::string(trimmedSrc) +
                      " to " + std::string(trimmedDest);
        recordTrace(cur, cur, "copy_hunter_backup", tracePayload, true, lastStatus_);
        return TransitionResult::success();
    }

    TransitionResult renameHunterBackup(std::string_view oldName,
                                        std::string_view newName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedOld = trimAscii(oldName);
        const std::string_view trimmedNew = trimAscii(newName);
        if (trimmedOld.empty()) {
            return failAndTrace(cur, cur, "rename_hunter_backup", trimmedOld,
                                "old snapshot name must not be empty");
        }
        if (trimmedNew.empty()) {
            return failAndTrace(cur, cur, "rename_hunter_backup", trimmedNew,
                                "new snapshot name must not be empty");
        }
        const std::string tracePayload =
            std::string(trimmedOld) + "=" + std::string(trimmedNew);
        bool renamed = false;
        try {
            renamed = store_.renameProfileBackup(trimmedOld, trimmedNew);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "rename_hunter_backup", tracePayload, ex.what());
        }
        if (!renamed) {
            return failAndTrace(cur, cur, "rename_hunter_backup", tracePayload,
                                "profile backup not found: " + std::string(trimmedOld));
        }
        lastStatus_ = "Renamed profile backup " + std::string(trimmedOld) +
                      " to " + std::string(trimmedNew);
        recordTrace(cur, cur, "rename_hunter_backup", tracePayload, true, lastStatus_);
        return TransitionResult::success();
    }

    TransitionResult clearHunterBackups() {
        const ScreenId cur = flow_.currentScreen();
        std::size_t removed = 0;
        try {
            removed = store_.clearProfileBackups();
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "clear_hunter_backups", {}, ex.what());
        }
        lastStatus_ = removed == 0u ? "No profile backups to clear"
                                    : ("Cleared " + std::to_string(removed) +
                                       " profile backup(s)");
        recordTrace(cur, cur, "clear_hunter_backups", std::to_string(removed), true, lastStatus_);
        return TransitionResult::success();
    }

    ScreenViewModel buildProfileBackupsViewModel(
        std::string_view title = "Profile Backups") const {
        ScreenViewModel vm;
        vm.screenId = ScreenId::ProfileSelect;
        vm.screenKey = "profile_backups";
        const std::string_view trimmedTitle = trimAscii(title);
        vm.title = !trimmedTitle.empty() ? std::string(trimmedTitle)
                                         : std::string("Profile Backups");
        vm.actions.push_back({"back", "Back", true, {}, {}});

        std::vector<std::string> names;
        try {
            names = store_.listProfileBackups();
        } catch (const std::exception& ex) {
            vm.summaryLines.push_back("Error: " + std::string(ex.what()));
            return vm;
        }

        vm.summaryLines.push_back("Backups: " + std::to_string(names.size()));
        for (const auto& name : names) {
            ScreenRow row;
            row.id = name;
            row.title = name;
            row.subtitle = "Snapshot directory: profile_backups/" + name;
            row.badge = "Backup";
            vm.rows.push_back(std::move(row));
        }
        return vm;
    }

    // Non-throwing wrapper around profile::diffProfiles().
    profile::ProfileDiff diffHunters(std::string_view baseHunter,
                                     std::string_view otherHunter) const {
        const std::string_view trimmedBase = trimAscii(baseHunter);
        const std::string_view trimmedOther = trimAscii(otherHunter);
        try {
            return profile::diffProfiles(store_, trimmedBase, trimmedOther);
        } catch (const std::exception& ex) {
            profile::ProfileDiff failed;
            failed.baseName = std::string(trimmedBase);
            failed.otherName = std::string(trimmedOther);
            failed.valid = false;
            failed.equal = false;
            failed.error = ex.what();
            return failed;
        }
    }

    // Non-throwing wrapper around profile::diffProfileBackup().
    profile::ProfileDiff diffHunterBackup(std::string_view hunterName,
                                          std::string_view snapshotName) const {
        const std::string_view trimmedHunter = trimAscii(hunterName);
        const std::string_view trimmedSnapshot = trimAscii(snapshotName);
        try {
            return profile::diffProfileBackup(store_, trimmedHunter, trimmedSnapshot);
        } catch (const std::exception& ex) {
            profile::ProfileDiff failed;
            failed.baseName = std::string(trimmedHunter);
            failed.otherName = std::string(trimmedSnapshot);
            failed.valid = false;
            failed.equal = false;
            failed.error = ex.what();
            return failed;
        }
    }

    // Builds a renderer-agnostic view model listing all profile backup snapshots
    // with career summary badges. Individual corrupt snapshots are flagged without throwing.
    ScreenViewModel buildProfileBackupSummariesViewModel(
        std::string_view title = "Profile Backup Summaries") const {
        ScreenViewModel vm;
        vm.screenId = ScreenId::ProfileSelect;
        vm.screenKey = "profile_backup_summaries";
        const std::string_view trimmedTitle = trimAscii(title);
        vm.title = !trimmedTitle.empty() ? std::string(trimmedTitle)
                                         : std::string("Profile Backup Summaries");
        vm.actions.push_back({"back", "Back", true, {}, {}});

        const auto summaries = listProfileBackupSummaries();
        std::size_t corruptCount = 0;
        vm.rows.reserve(summaries.size());
        for (const auto& sum : summaries) {
            vm.rows.push_back(formatProfileSummaryRow(sum, "Backup", corruptCount));
        }

        vm.summaryLines.push_back("Backups: " + std::to_string(summaries.size()));
        if (corruptCount > 0) {
            vm.summaryLines.push_back("Corrupt: " + std::to_string(corruptCount));
        }
        return vm;
    }

    // Non-throwing wrapper around profile::diffProfileBackups().
    profile::ProfileDiff diffHunterBackups(std::string_view baseSnapshot,
                                           std::string_view otherSnapshot) const {
        const std::string_view trimmedBase = trimAscii(baseSnapshot);
        const std::string_view trimmedOther = trimAscii(otherSnapshot);
        try {
            return profile::diffProfileBackups(store_, trimmedBase, trimmedOther);
        } catch (const std::exception& ex) {
            profile::ProfileDiff failed;
            failed.baseName = std::string(trimmedBase);
            failed.otherName = std::string(trimmedOther);
            failed.valid = false;
            failed.equal = false;
            failed.error = ex.what();
            return failed;
        }
    }

    // Non-throwing wrapper comparing the active hunter profile's persisted state
    // against another hunter profile.
    profile::ProfileDiff diffActiveHunter(std::string_view otherHunter) const {
        const std::string_view trimmedOther = trimAscii(otherHunter);
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            profile::ProfileDiff failed;
            failed.otherName = std::string(trimmedOther);
            failed.valid = false;
            failed.equal = false;
            failed.error = "no active hunter profile";
            return failed;
        }
        return diffHunters(active->name, trimmedOther);
    }

    // Non-throwing wrapper comparing the active hunter profile's persisted state
    // against a profile backup snapshot.
    profile::ProfileDiff diffActiveHunterBackup(std::string_view snapshotName) const {
        const std::string_view trimmedSnapshot = trimAscii(snapshotName);
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            profile::ProfileDiff failed;
            failed.otherName = std::string(trimmedSnapshot);
            failed.valid = false;
            failed.equal = false;
            failed.error = "no active hunter profile";
            return failed;
        }
        return diffHunterBackup(active->name, trimmedSnapshot);
    }

    // Builds a diff view model comparing the active hunter profile against another
    // hunter profile. Returns std::nullopt when no profile is active.
    std::optional<ScreenViewModel> buildActiveProfileDiffViewModel(
        std::string_view otherHunter,
        std::string_view title = "Active Profile Differences") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const profile::ProfileDiff diff = diffActiveHunter(otherHunter);
        return formatProfileDiffViewModel(diff, "profile_diff", title);
    }

    // Non-throwing wrapper comparing the persisted on-disk state of the active
    // hunter profile (base) against its in-memory HunterProfileState (other).
    // Episode markers are excluded because HunterProfileState does not store them.
    profile::ProfileDiff diffActiveHunterWithDisk() const {
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            profile::ProfileDiff failed;
            failed.valid = false;
            failed.equal = false;
            failed.error = "no active hunter profile";
            return failed;
        }
        std::optional<HunterProfileState> diskState;
        try {
            diskState = profile::loadProfileState(store_, active->name);
        } catch (const std::exception& ex) {
            profile::ProfileDiff failed;
            failed.baseName = active->name;
            failed.otherName = active->name;
            failed.valid = false;
            failed.equal = false;
            failed.error = ex.what();
            return failed;
        }
        if (!diskState.has_value()) {
            profile::ProfileDiff failed;
            failed.baseName = active->name;
            failed.otherName = active->name;
            failed.valid = false;
            failed.equal = false;
            failed.error = "active profile not found on disk: " + active->name;
            return failed;
        }
        return profile::diffProfileStates(*diskState, *active);
    }

    // Returns true when an active hunter profile exists, its on-disk snapshot is
    // readable, and the in-memory state differs from the persisted state.
    bool hasActiveProfileUnsavedChanges() const {
        const profile::ProfileDiff diff = diffActiveHunterWithDisk();
        return diff.valid && !diff.equal;
    }

    // Persists the currently active hunter profile to disk via the pre-validated
    // saveProfileState() path. Keeps currentScreen() unchanged.
    TransitionResult saveActiveHunter(bool updateLastHunter = true) {
        const ScreenId cur = flow_.currentScreen();
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return failAndTrace(cur, cur, "save_active_hunter", {},
                                "no active hunter profile");
        }
        const std::string name = active->name;
        try {
            profile::saveProfileState(store_, *active, updateLastHunter);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "save_active_hunter", name, ex.what());
        }
        lastStatus_ = "Saved hunter " + name;
        recordTrace(cur, cur, "save_active_hunter", name, true, lastStatus_);
        return TransitionResult::success();
    }

    // Reloads the currently active hunter profile from disk, discarding unsaved
    // in-memory changes (and any stale selected contract/briefing).
    TransitionResult reloadActiveHunter() {
        const ScreenId cur = flow_.currentScreen();
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return failAndTrace(cur, cur, "reload_active_hunter", {},
                                "no active hunter profile");
        }
        const std::string name = active->name;
        std::optional<HunterProfileState> loaded;
        try {
            loaded = profile::loadProfileState(store_, name);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "reload_active_hunter", name, ex.what());
        }
        if (!loaded.has_value()) {
            return failAndTrace(cur, cur, "reload_active_hunter", name,
                                "active profile not found on disk: " + name);
        }
        const TransitionResult res = flow_.selectProfile(std::move(*loaded));
        if (!res.ok) {
            return failAndTrace(cur, flow_.currentScreen(), "reload_active_hunter", name,
                                res.error);
        }
        lastStatus_ = "Reloaded hunter " + name;
        recordTrace(cur, flow_.currentScreen(), "reload_active_hunter", name, true, lastStatus_);
        return TransitionResult::success();
    }

    // Creates a backup snapshot of the currently active hunter profile.
    TransitionResult backupActiveHunter(std::string_view snapshotName) {
        const ScreenId cur = flow_.currentScreen();
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return failAndTrace(cur, cur, "backup_active_hunter", trimAscii(snapshotName),
                                "no active hunter profile");
        }
        const std::string name = active->name;
        return backupHunter(name, snapshotName);
    }

    // Restores a backup snapshot over the currently active hunter profile and
    // reloads the active in-memory state on success.
    TransitionResult restoreActiveHunterBackup(std::string_view snapshotName,
                                               bool overwriteExisting = true) {
        const ScreenId cur = flow_.currentScreen();
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return failAndTrace(cur, cur, "restore_active_hunter_backup", trimAscii(snapshotName),
                                "no active hunter profile");
        }
        const std::string name = active->name;
        return restoreHunterBackup(snapshotName, name, overwriteExisting);
    }

    // Copies the currently active hunter profile on disk to a new name.
    TransitionResult copyActiveHunter(std::string_view destName) {
        const ScreenId cur = flow_.currentScreen();
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return failAndTrace(cur, cur, "copy_active_hunter", trimAscii(destName),
                                "no active hunter profile");
        }
        const std::string name = active->name;
        return copyHunter(name, destName);
    }

    // Renames the currently active hunter profile on disk and updates the
    // active in-memory name, pending delete target, and config.cfg last_hunter.
    TransitionResult renameActiveHunter(std::string_view newName) {
        const ScreenId cur = flow_.currentScreen();
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return failAndTrace(cur, cur, "rename_active_hunter", trimAscii(newName),
                                "no active hunter profile");
        }
        const std::string name = active->name;
        return renameHunter(name, newName);
    }

    // Requests two-step delete confirmation for the currently active hunter profile.
    TransitionResult requestDeleteActiveHunter() {
        const ScreenId cur = flow_.currentScreen();
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return failAndTrace(cur, cur, "delete_active_hunter", {},
                                "no active hunter profile");
        }
        const std::string name = active->name;
        return requestDeleteHunter(name);
    }

    // Saves an episode marker file (ep<d1><d2>.dat) for the currently active hunter.
    TransitionResult saveActiveHunterEpisodeMarker(int firstDigit,
                                                   int secondDigit,
                                                   std::string_view token = "ABCDE") {
        const ScreenId cur = flow_.currentScreen();
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return failAndTrace(cur, cur, "save_active_episode_marker", {},
                                "no active hunter profile");
        }
        const std::string name = active->name;
        return saveHunterEpisodeMarker(name, firstDigit, secondDigit, token);
    }

    // Lists sorted valid episode marker basenames (ep11.dat..ep43.dat) on disk
    // for the currently active hunter. Returns empty if none is active or on error.
    std::vector<std::string> listActiveHunterEpisodeMarkers() const {
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return {};
        }
        return listHunterEpisodeMarkers(active->name);
    }

    // Loads and parses an episode marker (ep<d1><d2>.dat) for the currently active
    // hunter. Returns std::nullopt if no hunter is active, missing, or corrupt.
    std::optional<pp::EpisodeMarker> loadActiveHunterEpisodeMarker(int firstDigit,
                                                                   int secondDigit) const {
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return std::nullopt;
        }
        return loadHunterEpisodeMarker(active->name, firstDigit, secondDigit);
    }

    // Builds a view model listing persisted episode marker files (ep*.dat) for
    // the currently active hunter. Returns std::nullopt when no profile is active.
    std::optional<ScreenViewModel> buildActiveProfileEpisodeMarkersViewModel(
        std::string_view title = "Episode Markers") const {
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return std::nullopt;
        }
        return buildEpisodeMarkersViewModelFor(active->name, "active_profile_episode_markers",
                                               title, active->unlockedEpisode, active->credits);
    }

    // Deletes an episode marker file (ep<d1><d2>.dat) for the currently active hunter.
    TransitionResult deleteActiveHunterEpisodeMarker(int firstDigit, int secondDigit) {
        const ScreenId cur = flow_.currentScreen();
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return failAndTrace(cur, cur, "delete_active_episode_marker", {},
                                "no active hunter profile");
        }
        const std::string name = active->name;
        return deleteHunterEpisodeMarker(name, firstDigit, secondDigit);
    }

    // Clears all episode marker files (ep*.dat) for the currently active hunter.
    TransitionResult clearActiveHunterEpisodeMarkers() {
        const ScreenId cur = flow_.currentScreen();
        const auto& active = flow_.activeProfile();
        if (!active.has_value()) {
            return failAndTrace(cur, cur, "clear_active_episode_markers", {},
                                "no active hunter profile");
        }
        const std::string name = active->name;
        return clearHunterEpisodeMarkers(name);
    }

    // Builds a diff view model comparing the persisted on-disk active profile
    // against its in-memory state. Returns std::nullopt when no profile is active.
    std::optional<ScreenViewModel> buildActiveProfileUnsavedDiffViewModel(
        std::string_view title = "Unsaved Profile Changes") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const profile::ProfileDiff diff = diffActiveHunterWithDisk();
        return formatProfileDiffViewModel(diff, "active_profile_unsaved_diff", title);
    }

    // Builds a diff view model comparing the active hunter profile against a saved
    // backup snapshot. Returns std::nullopt when no profile is active.
    std::optional<ScreenViewModel> buildActiveProfileBackupDiffViewModel(
        std::string_view snapshotName,
        std::string_view title = "Active Profile Backup Differences") const {
        if (!flow_.activeProfile().has_value()) {
            return std::nullopt;
        }
        const profile::ProfileDiff diff = diffActiveHunterBackup(snapshotName);
        return formatProfileDiffViewModel(diff, "profile_backup_diff", title);
    }

    ScreenViewModel buildProfileBackupsDiffViewModel(
        std::string_view baseSnapshot,
        std::string_view otherSnapshot,
        std::string_view title = "Profile Backup Pair Differences") const {
        const profile::ProfileDiff diff = diffHunterBackups(baseSnapshot, otherSnapshot);
        return formatProfileDiffViewModel(diff, "profile_backups_diff", title);
    }

    ScreenViewModel buildProfileBackupDiffViewModel(
        std::string_view hunterName,
        std::string_view snapshotName,
        std::string_view title = "Profile Backup Differences") const {
        const profile::ProfileDiff diff = diffHunterBackup(hunterName, snapshotName);
        return formatProfileDiffViewModel(diff, "profile_backup_diff", title);
    }

    ScreenViewModel buildProfileDiffViewModel(
        std::string_view baseHunter,
        std::string_view otherHunter,
        std::string_view title = "Profile Differences") const {
        const profile::ProfileDiff diff = diffHunters(baseHunter, otherHunter);
        return formatProfileDiffViewModel(diff, "profile_diff", title);
    }

    static ScreenViewModel formatProfileDiffViewModel(
        const profile::ProfileDiff& diff,
        std::string_view screenKey,
        std::string_view title) {
        ScreenViewModel vm;
        vm.screenId = ScreenId::ProfileSelect;
        const std::string_view trimmedKey = trimAscii(screenKey);
        vm.screenKey = trimmedKey.empty() ? std::string("profile_diff") : std::string(trimmedKey);
        const std::string_view trimmedTitle = trimAscii(title);
        vm.title = trimmedTitle.empty() ? std::string("Profile Differences")
                                        : std::string(trimmedTitle);
        vm.actions.push_back({"back", "Back", true, {}, {}});

        const std::string baseName(trimAscii(diff.baseName));
        const std::string otherName(trimAscii(diff.otherName));
        vm.summaryLines.push_back("Base: " + baseName + " | Other: " + otherName);

        if (!diff.valid) {
            const std::string_view trimmedErr = trimAscii(diff.error);
            const std::string errText = trimmedErr.empty() ? std::string("Diff failed")
                                                           : std::string(trimmedErr);
            vm.summaryLines.push_back("Error: " + errText);
            ScreenRow row;
            row.id = "diff_error";
            row.title = "Diff failed";
            row.subtitle = errText;
            row.badge = "Error";
            vm.rows.push_back(std::move(row));
            return vm;
        }

        if (diff.equal) {
            vm.summaryLines.push_back("No differences found.");
            ScreenRow row;
            row.id = "diff_equal";
            row.title = "Profiles match";
            row.subtitle = baseName + " and " + otherName + " have identical state";
            row.badge = "Equal";
            vm.rows.push_back(std::move(row));
            return vm;
        }

        if (diff.creditsChanged) {
            vm.creditsBadge = formatCreditsBadge(diff.otherCredits);
            ScreenRow row;
            row.id = "diff_credits";
            row.title = "Credits";
            row.subtitle = std::to_string(diff.baseCredits) + " -> " +
                           std::to_string(diff.otherCredits);
            row.badge = "Changed";
            vm.rows.push_back(std::move(row));
        }
        if (diff.totalEarnedChanged) {
            ScreenRow row;
            row.id = "diff_total_earned";
            row.title = "Total Earned";
            row.subtitle = std::to_string(diff.baseTotalEarned) + " -> " +
                           std::to_string(diff.otherTotalEarned);
            row.badge = "Changed";
            vm.rows.push_back(std::move(row));
        }
        if (diff.unlockedEpisodeChanged) {
            ScreenRow row;
            row.id = "diff_episode";
            row.title = "Unlocked Episode";
            row.subtitle = "E" + std::to_string(diff.baseUnlockedEpisode.baseEpisode) +
                           "M" + std::to_string(diff.baseUnlockedEpisode.subEpisode) + " -> E" +
                           std::to_string(diff.otherUnlockedEpisode.baseEpisode) +
                           "M" + std::to_string(diff.otherUnlockedEpisode.subEpisode);
            row.badge = "Changed";
            vm.rows.push_back(std::move(row));
        }
        if (diff.equippedWeaponChanged) {
            const std::string_view baseW = trimAscii(diff.baseEquippedWeaponId);
            const std::string_view otherW = trimAscii(diff.otherEquippedWeaponId);
            ScreenRow row;
            row.id = "diff_equipped_weapon";
            row.title = "Equipped Weapon";
            row.subtitle = (baseW.empty() ? std::string("None") : std::string(baseW)) +
                           " -> " +
                           (otherW.empty() ? std::string("None") : std::string(otherW));
            row.badge = "Changed";
            vm.rows.push_back(std::move(row));
        }
        if (diff.equippedWeaponsChanged) {
            ScreenRow row;
            row.id = "diff_equipped_weapons";
            row.title = "Equipped Weapon Slots";
            row.subtitle = std::to_string(diff.baseEquippedWeaponIds.size()) + " -> " +
                           std::to_string(diff.otherEquippedWeaponIds.size()) + " slot(s)";
            row.badge = "Changed";
            vm.rows.push_back(std::move(row));
        }
        if (diff.trophyCountChanged) {
            ScreenRow row;
            row.id = "diff_trophy_count";
            row.title = "Trophy Count";
            row.subtitle = std::to_string(diff.baseTrophyCount) + " -> " +
                           std::to_string(diff.otherTrophyCount);
            row.badge = "Changed";
            vm.rows.push_back(std::move(row));
        }

        auto pushDiffItems = [&vm](const std::string& prefix,
                                   const std::string& badge,
                                   const std::vector<std::string>& items) {
            for (const auto& item : items) {
                const std::string_view trimmedItem = trimAscii(item);
                if (trimmedItem.empty()) {
                    continue;
                }
                const std::string itemText(trimmedItem);
                ScreenRow row;
                row.id = prefix + ":" + itemText;
                row.title = itemText;
                row.subtitle = prefix;
                row.badge = badge;
                vm.rows.push_back(std::move(row));
            }
        };

        pushDiffItems("weapon", "Added", diff.addedWeapons);
        pushDiffItems("weapon", "Removed", diff.removedWeapons);
        pushDiffItems("equipment", "Added", diff.addedEquipment);
        pushDiffItems("equipment", "Removed", diff.removedEquipment);
        pushDiffItems("equipped_equipment", "Added", diff.addedEquippedEquipment);
        pushDiffItems("equipped_equipment", "Removed", diff.removedEquippedEquipment);
        pushDiffItems("mission", "Added", diff.addedMissions);
        pushDiffItems("mission", "Removed", diff.removedMissions);
        pushDiffItems("marker", "Added", diff.addedEpisodeMarkers);
        pushDiffItems("marker", "Removed", diff.removedEpisodeMarkers);

        vm.summaryLines.push_back("Changes: " + std::to_string(vm.rows.size()));
        return vm;
    }

    TransitionResult selectContract(std::string_view contractObjectName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmed = trimAscii(contractObjectName);
        const TransitionResult res =
            flow_.selectContract(catalog_, trimmed, enforceEpisodeGate_);
        if (!res.ok) {
            return failAndTrace(cur, flow_.currentScreen(), "select_contract", trimmed,
                                res.error);
        }
        const ContractEntry* entry = catalog_.findContract(trimmed);
        const std::string_view canonicalName =
            entry ? std::string_view(entry->objectName) : trimmed;
        lastStatus_ = "Selected contract " + std::string(canonicalName);
        recordTrace(cur, flow_.currentScreen(), "select_contract", canonicalName, true,
                    lastStatus_);
        return res;
    }

    TransitionResult purchaseItemAndSave(StoreItem::Kind kind,
                                         std::string_view itemId,
                                         bool autoEquip = true,
                                         bool enforceEpisodeGate = true) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedId = trimAscii(itemId);
        CareerFlow prevFlow = flow_;
        const TransitionResult res = flow_.purchaseItem(catalog_, kind, trimmedId, enforceEpisodeGate);
        if (!res.ok) {
            return failAndTrace(cur, flow_.currentScreen(), "purchase_item", trimmedId, res.error);
        }
        const StoreItem* item = (kind == StoreItem::Kind::Weapon)
                                    ? catalog_.findWeapon(trimmedId)
                                    : catalog_.findEquipment(trimmedId);
        const std::string_view canonicalId = item ? std::string_view(item->id) : trimmedId;
        if (autoEquip) {
            if (kind == StoreItem::Kind::Weapon) {
                flow_.equipWeapon(canonicalId);
            } else {
                flow_.equipEquipment(canonicalId, true);
            }
        }
        if (flow_.activeProfile().has_value()) {
            try {
                profile::saveProfileState(store_, *flow_.activeProfile(), true);
            } catch (const std::exception& ex) {
                flow_ = std::move(prevFlow);
                return failAndTrace(cur, flow_.currentScreen(), "purchase_item", canonicalId,
                                    ex.what());
            }
        }
        lastStatus_ = "Purchased " + std::string(canonicalId);
        recordTrace(cur, flow_.currentScreen(), "purchase_item", canonicalId, true, lastStatus_);
        return TransitionResult::success();
    }

    TransitionResult equipWeaponAndSave(std::string_view weaponId) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedId = trimAscii(weaponId);
        const StoreItem* item = catalog_.findWeapon(trimmedId);
        const std::string_view canonicalId = item ? std::string_view(item->id) : trimmedId;
        CareerFlow prevFlow = flow_;
        const TransitionResult res = flow_.equipWeapon(canonicalId);
        if (!res.ok) {
            return failAndTrace(cur, flow_.currentScreen(), "equip_weapon", canonicalId, res.error);
        }
        if (flow_.activeProfile().has_value()) {
            try {
                profile::saveProfileState(store_, *flow_.activeProfile(), true);
            } catch (const std::exception& ex) {
                flow_ = std::move(prevFlow);
                return failAndTrace(cur, flow_.currentScreen(), "equip_weapon", canonicalId,
                                    ex.what());
            }
            lastStatus_ = "Equipped weapon " + std::string(canonicalId);
        }
        recordTrace(cur, flow_.currentScreen(), "equip_weapon", canonicalId, true, lastStatus_);
        return res;
    }

    TransitionResult equipWeaponSlotAndSave(std::string_view weaponId, bool equipped) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedId = trimAscii(weaponId);
        const StoreItem* item = catalog_.findWeapon(trimmedId);
        const std::string_view canonicalId = item ? std::string_view(item->id) : trimmedId;
        const std::string_view actionId = equipped ? "equip_weapon_slot" : "unequip_weapon_slot";
        CareerFlow prevFlow = flow_;
        const TransitionResult res = flow_.equipWeaponSlot(canonicalId, equipped);
        if (!res.ok) {
            return failAndTrace(cur, flow_.currentScreen(), actionId, canonicalId, res.error);
        }
        if (flow_.activeProfile().has_value()) {
            try {
                profile::saveProfileState(store_, *flow_.activeProfile(), true);
            } catch (const std::exception& ex) {
                flow_ = std::move(prevFlow);
                return failAndTrace(cur, flow_.currentScreen(), actionId, canonicalId, ex.what());
            }
            lastStatus_ = std::string(equipped ? "Equipped weapon " : "Unequipped weapon ") +
                          std::string(canonicalId);
        }
        recordTrace(cur, flow_.currentScreen(), actionId, canonicalId, true, lastStatus_);
        return res;
    }

    TransitionResult equipEquipmentAndSave(std::string_view equipmentId, bool equipped) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedId = trimAscii(equipmentId);
        const StoreItem* item = catalog_.findEquipment(trimmedId);
        const std::string_view canonicalId = item ? std::string_view(item->id) : trimmedId;
        const std::string_view actionId = equipped ? "equip_equipment" : "unequip_equipment";
        CareerFlow prevFlow = flow_;
        const TransitionResult res = flow_.equipEquipment(canonicalId, equipped);
        if (!res.ok) {
            return failAndTrace(cur, flow_.currentScreen(), actionId, canonicalId, res.error);
        }
        if (flow_.activeProfile().has_value()) {
            try {
                profile::saveProfileState(store_, *flow_.activeProfile(), true);
            } catch (const std::exception& ex) {
                flow_ = std::move(prevFlow);
                return failAndTrace(cur, flow_.currentScreen(), actionId, canonicalId, ex.what());
            }
            lastStatus_ = std::string(equipped ? "Equipped " : "Unequipped ") +
                          std::string(canonicalId);
        }
        recordTrace(cur, flow_.currentScreen(), actionId, canonicalId, true, lastStatus_);
        return res;
    }

    TransitionResult completeHuntAndSave(PostHuntOutcome outcome,
                                         bool unlockNextOnSuccess = false,
                                         std::string_view episodeToken = "ABCDE") {
        const ScreenId cur = flow_.currentScreen();
        const std::string missionName = outcome.missionObjectName;
        const bool succeeded = outcome.succeeded;
        CareerFlow prevFlow = flow_;
        TransitionResult res = flow_.finishHunt(std::move(outcome));
        if (!res.ok) {
            return failAndTrace(cur, flow_.currentScreen(), "complete_hunt", missionName, res.error);
        }
        {
            // Death dialog names the lost weapon with its original store name.
            std::optional<PostHuntOutcome>& doneOpt = flow_.mutableLastOutcome();
            if (doneOpt.has_value() && !doneOpt->lostWeaponId.empty()) {
                PostHuntOutcome& done = *doneOpt;
                const StoreItem* lostItem = catalog_.findWeapon(done.lostWeaponId);
                if (lostItem != nullptr && !lostItem->displayName.empty()) {
                    done.deathMessage = "You have lost your " + lostItem->displayName;
                    done.notes = done.deathMessage;
                }
            }
        }
        bool unlockedNext = false;
        if (succeeded && unlockNextOnSuccess && flow_.activeProfile().has_value()) {
            unlockedNext = flow_.unlockNextEpisode();
        }
        if (flow_.activeProfile().has_value()) {
            try {
                if (unlockedNext) {
                    profile::saveProfileStateAndEpisodeProgress(
                        store_, *flow_.activeProfile(), true, episodeToken);
                } else {
                    profile::saveProfileState(store_, *flow_.activeProfile(), true);
                }
            } catch (const std::exception& ex) {
                flow_ = std::move(prevFlow);
                return failAndTrace(cur, flow_.currentScreen(), "complete_hunt", missionName,
                                    ex.what());
            }
        }
        lastStatus_ = succeeded ? "Mission complete" : "Mission failed";
        recordTrace(cur, flow_.currentScreen(), "complete_hunt", missionName, true, lastStatus_);
        return TransitionResult::success();
    }

    SettingsSnapshot loadSettings() const {
        try {
            return profile::toSettingsSnapshot(store_.loadConfig());
        } catch (const std::exception&) {
            return SettingsSnapshot{};
        }
    }

    // Returns last_mission from sandbox config.cfg (0x005F8950), or empty string if
    // unset, whitespace-only, missing, corrupt, or unreadable.
    std::string loadLastMission() const {
        try {
            return store_.loadConfig().lastMission();
        } catch (const std::exception&) {
            return {};
        }
    }

    // Persists last_mission into sandbox config.cfg (0x005F8950), normalizing
    // whitespace-only values to empty string.
    TransitionResult saveLastMission(std::string_view missionObjectName) {
        const ScreenId cur = flow_.currentScreen();
        try {
            profile::GameConfig cfg = store_.loadConfig();
            cfg.setLastMission(missionObjectName);
            const std::string normalized = cfg.lastMission();
            store_.saveConfig(cfg);
            lastStatus_ = normalized.empty() ? "Cleared last mission"
                                             : "Saved last mission " + normalized;
            recordTrace(cur, cur, "save_last_mission", normalized, true, lastStatus_);
            return TransitionResult::success();
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "save_last_mission", trimAscii(missionObjectName), ex.what());
        }
    }

    // Loads last_mission from sandbox config.cfg (0x005F4E90 / 0x005F8950) and
    // selects it via CareerFlow::selectContract(), respecting enforceEpisodeGate_.
    TransitionResult selectLastMission() {
        const ScreenId cur = flow_.currentScreen();
        std::string lastMission;
        try {
            lastMission = store_.loadConfig().lastMission();
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "select_last_mission", {}, ex.what());
        }
        if (!hasNonWhitespace(lastMission)) {
            return failAndTrace(cur, cur, "select_last_mission", {}, "no last mission saved");
        }
        const TransitionResult res =
            flow_.selectContract(catalog_, lastMission, enforceEpisodeGate_);
        if (!res.ok) {
            return failAndTrace(cur, flow_.currentScreen(), "select_last_mission", lastMission,
                                res.error);
        }
        const ContractEntry* entry = catalog_.findContract(lastMission);
        const std::string_view canonicalName =
            entry ? std::string_view(entry->objectName) : std::string_view(lastMission);
        lastStatus_ = "Selected last mission " + std::string(canonicalName);
        recordTrace(cur, flow_.currentScreen(), "select_last_mission", canonicalName, true,
                    lastStatus_);
        return res;
    }

    // Builds the Settings view model backed by sandbox config.cfg (falling back
    // to default SettingsSnapshot values if config.cfg is missing, corrupt, or unreadable).
    ScreenViewModel buildSettingsViewModel() const {
        return buildSettingsView(loadSettings());
    }

    // Loads active `bind` entries from sandbox config.cfg (empty on missing/corrupt config).
    std::vector<ActiveControlBind> activeControlBinds() const {
        std::vector<ActiveControlBind> active;
        try {
            const auto binds = store_.loadConfig().binds();
            active.reserve(binds.size());
            for (const auto& b : binds) {
                active.push_back({b.key, b.primaryCommand, b.secondaryCommand});
            }
        } catch (const std::exception&) {
            active.clear();
        }
        return active;
    }

    // Returns all active keys bound (as primary or secondary) to <command>.
    std::vector<std::string> boundKeysForCommand(std::string_view command) const {
        std::vector<std::string> keys;
        const std::string_view trimmed = trimAscii(command);
        if (trimmed.empty()) {
            return keys;
        }
        for (const auto& b : activeControlBinds()) {
            if (hasNonWhitespace(b.key) &&
                (trimAscii(b.primaryCommand) == trimmed ||
                 trimAscii(b.secondaryCommand) == trimmed)) {
                keys.push_back(b.key);
            }
        }
        return keys;
    }

    // Returns true if any active `bind` entry references <command> as primary or secondary.
    bool isControlCommandBound(std::string_view command) const {
        return !boundKeysForCommand(command).empty();
    }

    // Returns the number of active `bind` entries referencing <command>.
    std::size_t controlBindCountForCommand(std::string_view command) const {
        return boundKeysForCommand(command).size();
    }

    // Returns all unique non-empty commands referenced by active `bind` entries
    // in sandbox config.cfg (preserving first-seen order).
    std::vector<std::string> boundControlCommands() const {
        std::vector<std::string> commands;
        auto pushUnique = [&commands](std::string_view cmd) {
            const std::string_view trimmed = trimAscii(cmd);
            if (trimmed.empty()) {
                return;
            }
            if (std::find(commands.begin(), commands.end(), trimmed) == commands.end()) {
                commands.emplace_back(trimmed);
            }
        };
        for (const auto& b : activeControlBinds()) {
            pushUnique(b.primaryCommand);
            pushUnique(b.secondaryCommand);
        }
        return commands;
    }

    // Clears the secondary command slot of the active bind for <key> in sandbox config.cfg.
    TransitionResult clearSecondaryControlBind(std::string_view key) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedKey = trimAscii(key);
        if (trimmedKey.empty()) {
            return failAndTrace(cur, cur, "clear_secondary_bind", trimmedKey,
                                "bind key must not be empty");
        }
        profile::GameConfig cfg;
        bool cleared = false;
        try {
            cfg = store_.loadConfig();
            cleared = cfg.clearSecondaryBind(trimmedKey);
            if (cleared) {
                store_.saveConfig(cfg);
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "clear_secondary_bind", trimmedKey, ex.what());
        }
        lastStatus_ = cleared ? ("Cleared secondary bind for " + std::string(trimmedKey))
                              : ("No secondary bind to clear for " + std::string(trimmedKey));
        recordTrace(cur, cur, "clear_secondary_bind", trimmedKey, true, lastStatus_);
        return TransitionResult::success();
    }

    // Returns true if <key> has an active bind with a non-empty secondary command.
    bool hasSecondaryControlBind(std::string_view key) const {
        const std::string_view trimmedKey = trimAscii(key);
        if (trimmedKey.empty()) {
            return false;
        }
        const auto b = bindForKey(trimmedKey);
        return b.has_value() && hasNonWhitespace(b->secondaryCommand);
    }

    // Updates only the secondary command slot of an existing bind for <key> in sandbox config.cfg.
    TransitionResult setSecondaryControlBind(std::string_view key,
                                             std::string_view secondaryCommand) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedKey = trimAscii(key);
        const std::string_view trimmedCmd = trimAscii(secondaryCommand);
        if (trimmedKey.empty()) {
            return failAndTrace(cur, cur, "set_secondary_bind", trimmedKey,
                                "bind key must not be empty");
        }
        if (trimmedCmd.empty()) {
            return failAndTrace(cur, cur, "set_secondary_bind", trimmedKey,
                                "secondary bind command must not be empty");
        }
        profile::GameConfig cfg;
        bool updated = false;
        try {
            cfg = store_.loadConfig();
            updated = cfg.setSecondaryBind(trimmedKey, trimmedCmd);
            if (!updated) {
                return failAndTrace(cur, cur, "set_secondary_bind", trimmedKey,
                                    "bind not found for key: " + std::string(trimmedKey));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "set_secondary_bind", trimmedKey, ex.what());
        }
        lastStatus_ = "Set secondary bind for " + std::string(trimmedKey) + " to " +
                      std::string(trimmedCmd);
        recordTrace(cur, cur, "set_secondary_bind", trimmedKey, true, lastStatus_);
        return TransitionResult::success();
    }

    // Promotes the secondary command of <key> to primary and clears secondary in sandbox config.cfg.
    TransitionResult promoteSecondaryControlBind(std::string_view key) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedKey = trimAscii(key);
        if (trimmedKey.empty()) {
            return failAndTrace(cur, cur, "promote_secondary_bind", trimmedKey,
                                "bind key must not be empty");
        }
        profile::GameConfig cfg;
        bool promoted = false;
        try {
            cfg = store_.loadConfig();
            promoted = cfg.promoteSecondaryBind(trimmedKey);
            if (promoted) {
                store_.saveConfig(cfg);
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "promote_secondary_bind", trimmedKey, ex.what());
        }
        if (!promoted) {
            return failAndTrace(cur, cur, "promote_secondary_bind", trimmedKey,
                                "no secondary bind to promote for key: " + std::string(trimmedKey));
        }
        lastStatus_ = "Promoted secondary bind for " + std::string(trimmedKey);
        recordTrace(cur, cur, "promote_secondary_bind", trimmedKey, true, lastStatus_);
        return TransitionResult::success();
    }

    // Returns the number of unique active `bind` entries in sandbox config.cfg.
    std::size_t controlBindCount() const {
        return activeControlBinds().size();
    }

    // Returns true if <key> has an active `bind` entry in sandbox config.cfg.
    bool hasControlBind(std::string_view key) const {
        return bindForKey(key).has_value();
    }

    // Returns the active `bind` entry for <key> from sandbox config.cfg (nullopt on missing/corrupt config).
    std::optional<ActiveControlBind> bindForKey(std::string_view key) const {
        const std::string_view trimmedKey = trimAscii(key);
        if (trimmedKey.empty()) {
            return std::nullopt;
        }
        try {
            const auto b = store_.loadConfig().bindForKey(trimmedKey);
            if (!b.has_value()) {
                return std::nullopt;
            }
            return ActiveControlBind{b->key, b->primaryCommand, b->secondaryCommand};
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }

    // Builds the Controls screen view model populated with any active `bind` entries
    // from sandbox config.cfg.
    ScreenViewModel buildControlsViewModel() const {
        return buildControlsView(activeControlBinds());
    }

    // Builds the renderer-agnostic layouts view model hydrated with active
    // `layout` directives from sandbox config.cfg (falls back to empty list on
    // missing/corrupt/unreadable config.cfg).
    ScreenViewModel buildLayoutsViewModel() const {
        std::vector<ActiveLayoutDirective> active;
        try {
            const auto recs = store_.loadConfig().layouts();
            active.reserve(recs.size());
            for (const auto& r : recs) {
                active.push_back({r.mode, r.target, r.screenRef});
            }
        } catch (const std::exception&) {
            active.clear();
        }
        return buildLayoutsView(active);
    }

    // Loads active `set <key> <value>` records from sandbox config.cfg (returns
    // empty list on missing/corrupt/unreadable config.cfg).
    std::vector<pp::SetRecord> activeSettings() const {
        try {
            return store_.loadConfig().settings();
        } catch (const std::exception&) {
            return {};
        }
    }

    // Returns the number of unique active `set` records in sandbox config.cfg.
    std::size_t settingCount() const {
        return activeSettings().size();
    }

    // Returns true if sandbox config.cfg contains a `set` record for <key>.
    bool hasSettingKey(std::string_view key) const {
        const std::string_view trimmedKey = trimAscii(key);
        if (trimmedKey.empty()) {
            return false;
        }
        try {
            return store_.loadConfig().hasSettingKey(trimmedKey);
        } catch (const std::exception&) {
            return false;
        }
    }

    // Removes all `set` records matching <key> from sandbox config.cfg while
    // preserving `bind`, `layout`, and other `set` records.
    TransitionResult removeSetting(std::string_view key) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedKey = trimAscii(key);
        if (trimmedKey.empty()) {
            return failAndTrace(cur, cur, "remove_setting", trimmedKey,
                                "setting key must not be empty");
        }
        profile::GameConfig cfg;
        bool removed = false;
        try {
            cfg = store_.loadConfig();
            removed = cfg.removeSetting(trimmedKey);
            if (!removed) {
                return failAndTrace(cur, cur, "remove_setting", trimmedKey,
                                    "setting not found: " + std::string(trimmedKey));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "remove_setting", trimmedKey, ex.what());
        }
        lastStatus_ = "Removed setting " + std::string(trimmedKey);
        recordTrace(cur, cur, "remove_setting", trimmedKey, true, lastStatus_);
        return TransitionResult::success();
    }

    // Builds the renderer-agnostic cvar view model hydrated with active `set`
    // records from sandbox config.cfg (falls back to empty list on
    // missing/corrupt/unreadable config.cfg). Empty/whitespace-only prefixFilter
    // shows all active cvars; filterScope selects All, VerifiedOnly, or CustomOnly;
    // kindFilter optionally restricts to Bool, Int, or String verified cvars.
    ScreenViewModel buildCvarsViewModel(std::string_view prefixFilter = {},
                                        CvarFilterScope filterScope = CvarFilterScope::All,
                                        std::optional<CvarKind> kindFilter = std::nullopt) const {
        std::vector<ActiveCvarSetting> active;
        try {
            const auto recs = store_.loadConfig().settings();
            active.reserve(recs.size());
            for (const auto& r : recs) {
                active.push_back({r.key, r.value.text});
            }
        } catch (const std::exception&) {
            active.clear();
        }
        return buildCvarsView(active, prefixFilter, filterScope, kindFilter);
    }

    // Returns sorted `set` differences between sandbox config.cfg and <other>.
    // Falls back to an empty GameConfig if sandbox config.cfg cannot be loaded.
    std::vector<CvarDiffEntry> diffSettingsWithConfig(const profile::GameConfig& other) const {
        const profile::GameConfig current = loadConfig().value_or(profile::GameConfig{});
        std::vector<CvarDiffEntry> out;
        for (const auto& d : current.diffSettings(other)) {
            out.push_back({d.key, d.baseValue, d.otherValue});
        }
        return out;
    }

    // Returns sorted `set` differences between default SettingsSnapshot values
    // and sandbox config.cfg (added/removed/changed keys).
    std::vector<CvarDiffEntry> diffSettingsWithDefaults() const {
        profile::GameConfig defaultsCfg;
        profile::applySettingsSnapshot(defaultsCfg, SettingsSnapshot{});
        const profile::GameConfig current = loadConfig().value_or(profile::GameConfig{});
        std::vector<CvarDiffEntry> out;
        for (const auto& d : defaultsCfg.diffSettings(current)) {
            out.push_back({d.key, d.baseValue, d.otherValue});
        }
        return out;
    }

    ScreenViewModel buildCvarsDiffViewModel(const profile::GameConfig& other,
                                            std::string_view title = "Config Differences") const {
        return buildCvarsDiffView(diffSettingsWithConfig(other), title);
    }

    ScreenViewModel buildCvarsDefaultsDiffViewModel() const {
        return buildCvarsDiffView(diffSettingsWithDefaults(), "Differences From Defaults");
    }

    // Returns sorted `bind` differences between sandbox config.cfg and <other>.
    // Falls back to an empty GameConfig if sandbox config.cfg cannot be loaded.
    std::vector<ControlBindDiffEntry> diffBindsWithConfig(
        const profile::GameConfig& other) const {
        const profile::GameConfig current = loadConfig().value_or(profile::GameConfig{});
        std::vector<ControlBindDiffEntry> out;
        for (const auto& d : current.diffBinds(other)) {
            ControlBindDiffEntry entry;
            entry.key = d.key;
            if (d.baseRecord.has_value()) {
                entry.baseBind = ActiveControlBind{
                    d.baseRecord->key, d.baseRecord->primaryCommand, d.baseRecord->secondaryCommand};
            }
            if (d.otherRecord.has_value()) {
                entry.otherBind = ActiveControlBind{
                    d.otherRecord->key, d.otherRecord->primaryCommand, d.otherRecord->secondaryCommand};
            }
            out.push_back(std::move(entry));
        }
        return out;
    }

    ScreenViewModel buildControlsDiffViewModel(
        const profile::GameConfig& other,
        std::string_view title = "Control Bind Differences") const {
        return buildControlsDiffView(diffBindsWithConfig(other), title);
    }

    // Returns sorted `layout` differences between sandbox config.cfg and <other>.
    // Falls back to an empty GameConfig if sandbox config.cfg cannot be loaded.
    std::vector<LayoutDiffEntry> diffLayoutsWithConfig(
        const profile::GameConfig& other) const {
        const profile::GameConfig current = loadConfig().value_or(profile::GameConfig{});
        std::vector<LayoutDiffEntry> out;
        for (const auto& d : current.diffLayouts(other)) {
            LayoutDiffEntry entry;
            entry.target = d.target;
            if (d.baseRecord.has_value()) {
                entry.baseLayout = ActiveLayoutDirective{
                    d.baseRecord->mode, d.baseRecord->target, d.baseRecord->screenRef};
            }
            if (d.otherRecord.has_value()) {
                entry.otherLayout = ActiveLayoutDirective{
                    d.otherRecord->mode, d.otherRecord->target, d.otherRecord->screenRef};
            }
            out.push_back(std::move(entry));
        }
        return out;
    }

    // Returns sorted `layout` differences between authentic default layouts
    // (kAuthenticLayouts) and sandbox config.cfg.
    std::vector<LayoutDiffEntry> diffLayoutsWithDefaults() const {
        profile::GameConfig defaultsCfg;
        for (const auto& entry : kAuthenticLayouts) {
            defaultsCfg.setLayout(entry.mode, entry.target, entry.screenRef);
        }
        const profile::GameConfig current = loadConfig().value_or(profile::GameConfig{});
        std::vector<LayoutDiffEntry> out;
        for (const auto& d : defaultsCfg.diffLayouts(current)) {
            LayoutDiffEntry entry;
            entry.target = d.target;
            if (d.baseRecord.has_value()) {
                entry.baseLayout = ActiveLayoutDirective{
                    d.baseRecord->mode, d.baseRecord->target, d.baseRecord->screenRef};
            }
            if (d.otherRecord.has_value()) {
                entry.otherLayout = ActiveLayoutDirective{
                    d.otherRecord->mode, d.otherRecord->target, d.otherRecord->screenRef};
            }
            out.push_back(std::move(entry));
        }
        return out;
    }

    ScreenViewModel buildLayoutsDiffViewModel(
        const profile::GameConfig& other,
        std::string_view title = "Layout Differences") const {
        return buildLayoutsDiffView(diffLayoutsWithConfig(other), title);
    }

    ScreenViewModel buildLayoutsDefaultsDiffViewModel() const {
        return buildLayoutsDiffView(diffLayoutsWithDefaults(), "Layout Differences From Defaults");
    }

    // Builds a unified diff view model across `set`, `bind`, and `layout` records
    // between two GameConfig values.
    static ScreenViewModel formatConfigDiffViewModel(
        const profile::GameConfig& base,
        const profile::GameConfig& other,
        std::string_view title = "Config Differences") {
        std::vector<CvarDiffEntry> settingDiffs;
        for (const auto& d : base.diffSettings(other)) {
            settingDiffs.push_back({d.key, d.baseValue, d.otherValue});
        }
        std::vector<ControlBindDiffEntry> bindDiffs;
        for (const auto& d : base.diffBinds(other)) {
            ControlBindDiffEntry entry;
            entry.key = d.key;
            if (d.baseRecord.has_value()) {
                entry.baseBind = ActiveControlBind{
                    d.baseRecord->key, d.baseRecord->primaryCommand, d.baseRecord->secondaryCommand};
            }
            if (d.otherRecord.has_value()) {
                entry.otherBind = ActiveControlBind{
                    d.otherRecord->key, d.otherRecord->primaryCommand, d.otherRecord->secondaryCommand};
            }
            bindDiffs.push_back(std::move(entry));
        }
        std::vector<LayoutDiffEntry> layoutDiffs;
        for (const auto& d : base.diffLayouts(other)) {
            LayoutDiffEntry entry;
            entry.target = d.target;
            if (d.baseRecord.has_value()) {
                entry.baseLayout = ActiveLayoutDirective{
                    d.baseRecord->mode, d.baseRecord->target, d.baseRecord->screenRef};
            }
            if (d.otherRecord.has_value()) {
                entry.otherLayout = ActiveLayoutDirective{
                    d.otherRecord->mode, d.otherRecord->target, d.otherRecord->screenRef};
            }
            layoutDiffs.push_back(std::move(entry));
        }
        return buildConfigDiffSummaryView(settingDiffs, bindDiffs, layoutDiffs, title);
    }

    // Builds a unified diff view model across `set`, `bind`, and `layout` records
    // between sandbox config.cfg and <other>.
    ScreenViewModel buildConfigDiffViewModel(
        const profile::GameConfig& other,
        std::string_view title = "Config Differences") const {
        return buildConfigDiffSummaryView(diffSettingsWithConfig(other),
                                          diffBindsWithConfig(other),
                                          diffLayoutsWithConfig(other),
                                          title);
    }

    // Builds a unified diff view model comparing verified cvar defaults and
    // authentic layout defaults (kAuthenticLayouts) against <target>.
    // Default keybind presets are not yet verified from disassembly, so bind
    // diffs remain empty.
    static ScreenViewModel formatConfigDefaultsDiffViewModel(
        const profile::GameConfig& target,
        std::string_view title = "Config Differences From Defaults") {
        profile::GameConfig defaultSettingsCfg;
        profile::applySettingsSnapshot(defaultSettingsCfg, SettingsSnapshot{});
        std::vector<CvarDiffEntry> settingDiffs;
        for (const auto& d : defaultSettingsCfg.diffSettings(target)) {
            settingDiffs.push_back({d.key, d.baseValue, d.otherValue});
        }

        profile::GameConfig defaultLayoutsCfg;
        for (const auto& entry : kAuthenticLayouts) {
            defaultLayoutsCfg.setLayout(entry.mode, entry.target, entry.screenRef);
        }
        std::vector<LayoutDiffEntry> layoutDiffs;
        for (const auto& d : defaultLayoutsCfg.diffLayouts(target)) {
            LayoutDiffEntry entry;
            entry.target = d.target;
            if (d.baseRecord.has_value()) {
                entry.baseLayout = ActiveLayoutDirective{
                    d.baseRecord->mode, d.baseRecord->target, d.baseRecord->screenRef};
            }
            if (d.otherRecord.has_value()) {
                entry.otherLayout = ActiveLayoutDirective{
                    d.otherRecord->mode, d.otherRecord->target, d.otherRecord->screenRef};
            }
            layoutDiffs.push_back(std::move(entry));
        }

        return buildConfigDiffSummaryView(settingDiffs, {}, layoutDiffs, title);
    }

    // Builds a unified diff view model comparing verified cvar defaults and
    // authentic layout defaults (kAuthenticLayouts) against sandbox config.cfg.
    // Default keybind presets are not yet verified from disassembly, so bind
    // diffs remain empty.
    ScreenViewModel buildConfigDefaultsDiffViewModel() const {
        const profile::GameConfig current = loadConfig().value_or(profile::GameConfig{});
        return formatConfigDefaultsDiffViewModel(current, "Config Differences From Defaults");
    }

    // Merges active (last-wins) `set` records from <source> into sandbox config.cfg.
    TransitionResult mergeSettingsFromConfig(const profile::GameConfig& source,
                                             bool overwriteExisting = true) {
        const ScreenId cur = flow_.currentScreen();
        std::size_t merged = 0;
        try {
            profile::GameConfig cfg = store_.loadConfig();
            merged = cfg.mergeSettings(source, overwriteExisting);
            if (merged > 0) {
                store_.saveConfig(cfg);
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "merge_settings", {}, ex.what());
        }
        lastStatus_ = "Merged " + std::to_string(merged) + " setting(s)";
        recordTrace(cur, cur, "merge_settings", std::to_string(merged), true, lastStatus_);
        return TransitionResult::success();
    }

    // Merges active (last-wins) `bind` records from <source> into sandbox config.cfg.
    TransitionResult mergeBindsFromConfig(const profile::GameConfig& source,
                                          bool overwriteExisting = true) {
        const ScreenId cur = flow_.currentScreen();
        std::size_t merged = 0;
        try {
            profile::GameConfig cfg = store_.loadConfig();
            merged = cfg.mergeBinds(source, overwriteExisting);
            if (merged > 0) {
                store_.saveConfig(cfg);
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "merge_binds", {}, ex.what());
        }
        lastStatus_ = "Merged " + std::to_string(merged) + " bind(s)";
        recordTrace(cur, cur, "merge_binds", std::to_string(merged), true, lastStatus_);
        return TransitionResult::success();
    }

    // Merges active (last-wins) `layout` records from <source> into sandbox config.cfg.
    TransitionResult mergeLayoutsFromConfig(const profile::GameConfig& source,
                                            bool overwriteExisting = true) {
        const ScreenId cur = flow_.currentScreen();
        std::size_t merged = 0;
        try {
            profile::GameConfig cfg = store_.loadConfig();
            merged = cfg.mergeLayouts(source, overwriteExisting);
            if (merged > 0) {
                store_.saveConfig(cfg);
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "merge_layouts", {}, ex.what());
        }
        lastStatus_ = "Merged " + std::to_string(merged) + " layout(s)";
        recordTrace(cur, cur, "merge_layouts", std::to_string(merged), true, lastStatus_);
        return TransitionResult::success();
    }

    // Atomically merges active (last-wins) `set`, `bind`, and `layout` records
    // from <source> into sandbox config.cfg in a single load/save cycle.
    TransitionResult mergeConfigFrom(const profile::GameConfig& source,
                                     bool overwriteExisting = true) {
        const ScreenId cur = flow_.currentScreen();
        profile::GameConfig::ConfigMergeStats stats;
        try {
            profile::GameConfig cfg = store_.loadConfig();
            stats = cfg.merge(source, overwriteExisting);
            if (stats.total() > 0) {
                store_.saveConfig(cfg);
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "merge_config", {}, ex.what());
        }
        lastStatus_ = "Merged " + std::to_string(stats.total()) + " config entry(ies) (" +
                      std::to_string(stats.settingsMerged) + " set, " +
                      std::to_string(stats.bindsMerged) + " bind, " +
                      std::to_string(stats.layoutsMerged) + " layout)";
        recordTrace(cur, cur, "merge_config", std::to_string(stats.total()), true, lastStatus_);
        return TransitionResult::success();
    }

    // Lists named config backups stored under <sandbox>/config_backups/*.cfg.
    std::vector<std::string> listConfigBackups() const {
        try {
            return store_.listConfigBackups();
        } catch (const std::exception&) {
            return {};
        }
    }

    // Saves a validated snapshot of sandbox config.cfg to config_backups/<snapshotName>.cfg.
    TransitionResult backupConfig(std::string_view snapshotName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmed = trimAscii(snapshotName);
        if (trimmed.empty()) {
            return failAndTrace(cur, cur, "backup_config", trimmed,
                                "backup name must not be empty");
        }
        bool saved = false;
        try {
            saved = store_.backupConfig(trimmed);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "backup_config", trimmed, ex.what());
        }
        if (!saved) {
            return failAndTrace(cur, cur, "backup_config", trimmed,
                                "no config.cfg to back up");
        }
        lastStatus_ = "Backed up config to " + std::string(trimmed);
        recordTrace(cur, cur, "backup_config", trimmed, true, lastStatus_);
        return TransitionResult::success();
    }

    // Restores config_backups/<snapshotName>.cfg into sandbox config.cfg after validation.
    TransitionResult restoreConfig(std::string_view snapshotName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmed = trimAscii(snapshotName);
        if (trimmed.empty()) {
            return failAndTrace(cur, cur, "restore_config", trimmed,
                                "backup name must not be empty");
        }
        bool restored = false;
        try {
            restored = store_.restoreConfig(trimmed);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "restore_config", trimmed, ex.what());
        }
        if (!restored) {
            return failAndTrace(cur, cur, "restore_config", trimmed,
                                "config backup not found: " + std::string(trimmed));
        }
        lastStatus_ = "Restored config from " + std::string(trimmed);
        recordTrace(cur, cur, "restore_config", trimmed, true, lastStatus_);
        return TransitionResult::success();
    }

    // Deletes config_backups/<snapshotName>.cfg if present.
    TransitionResult deleteConfigBackup(std::string_view snapshotName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmed = trimAscii(snapshotName);
        if (trimmed.empty()) {
            return failAndTrace(cur, cur, "delete_config_backup", trimmed,
                                "backup name must not be empty");
        }
        bool removed = false;
        try {
            removed = store_.deleteConfigBackup(trimmed);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "delete_config_backup", trimmed, ex.what());
        }
        if (!removed) {
            return failAndTrace(cur, cur, "delete_config_backup", trimmed,
                                "config backup not found: " + std::string(trimmed));
        }
        lastStatus_ = "Deleted config backup " + std::string(trimmed);
        recordTrace(cur, cur, "delete_config_backup", trimmed, true, lastStatus_);
        return TransitionResult::success();
    }

    // Returns true if config_backups/<snapshotName>.cfg exists as a regular file.
    bool configBackupExists(std::string_view snapshotName) const {
        const std::string_view trimmed = trimAscii(snapshotName);
        if (trimmed.empty()) {
            return false;
        }
        try {
            return store_.configBackupExists(trimmed);
        } catch (const std::exception&) {
            return false;
        }
    }

    // Copies config_backups/<sourceName>.cfg to config_backups/<destName>.cfg after validation.
    TransitionResult copyConfigBackup(std::string_view sourceName,
                                      std::string_view destName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedSrc = trimAscii(sourceName);
        const std::string_view trimmedDst = trimAscii(destName);
        if (trimmedSrc.empty()) {
            return failAndTrace(cur, cur, "copy_config_backup", trimmedSrc,
                                "source backup name must not be empty");
        }
        if (trimmedDst.empty()) {
            return failAndTrace(cur, cur, "copy_config_backup", trimmedDst,
                                "destination backup name must not be empty");
        }
        bool copied = false;
        try {
            copied = store_.copyConfigBackup(trimmedSrc, trimmedDst);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "copy_config_backup", trimmedDst, ex.what());
        }
        if (!copied) {
            return failAndTrace(cur, cur, "copy_config_backup", trimmedSrc,
                                "config backup not found: " + std::string(trimmedSrc));
        }
        lastStatus_ = "Copied config backup " + std::string(trimmedSrc) + " to " +
                      std::string(trimmedDst);
        recordTrace(cur, cur, "copy_config_backup", trimmedDst, true, lastStatus_);
        return TransitionResult::success();
    }

    // Renames config_backups/<oldName>.cfg to config_backups/<newName>.cfg after validation.
    TransitionResult renameConfigBackup(std::string_view oldName,
                                        std::string_view newName) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedOld = trimAscii(oldName);
        const std::string_view trimmedNew = trimAscii(newName);
        if (trimmedOld.empty()) {
            return failAndTrace(cur, cur, "rename_config_backup", trimmedOld,
                                "old backup name must not be empty");
        }
        if (trimmedNew.empty()) {
            return failAndTrace(cur, cur, "rename_config_backup", trimmedNew,
                                "new backup name must not be empty");
        }
        bool renamed = false;
        try {
            renamed = store_.renameConfigBackup(trimmedOld, trimmedNew);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "rename_config_backup", trimmedNew, ex.what());
        }
        if (!renamed) {
            return failAndTrace(cur, cur, "rename_config_backup", trimmedOld,
                                "config backup not found: " + std::string(trimmedOld));
        }
        lastStatus_ = "Renamed config backup " + std::string(trimmedOld) + " to " +
                      std::string(trimmedNew);
        recordTrace(cur, cur, "rename_config_backup", trimmedNew, true, lastStatus_);
        return TransitionResult::success();
    }

    // Deletes all regular *.cfg files under config_backups/ while leaving other files intact.
    TransitionResult clearConfigBackups() {
        const ScreenId cur = flow_.currentScreen();
        std::size_t removed = 0;
        try {
            removed = store_.clearConfigBackups();
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "clear_config_backups", {}, ex.what());
        }
        lastStatus_ = removed == 0u ? "No config backups to clear"
                                    : ("Cleared " + std::to_string(removed) +
                                       " config backup(s)");
        recordTrace(cur, cur, "clear_config_backups", std::to_string(removed), true, lastStatus_);
        return TransitionResult::success();
    }

    // Returns sorted summaries for all saved config backups inside config_backups/
    // without throwing on individual corrupt snapshots.
    std::vector<ConfigBackupInfo> listConfigBackupSummaries() const {
        std::vector<ConfigBackupInfo> items;
        std::vector<std::string> names;
        try {
            names = store_.listConfigBackups();
        } catch (const std::exception&) {
            return items;
        }
        items.reserve(names.size());
        for (const auto& name : names) {
            if (auto info = loadConfigBackupSummary(name); info.has_value()) {
                items.push_back(std::move(*info));
            }
        }
        return items;
    }

    // Builds a renderer-agnostic view model listing all saved config backups and
    // their summary counts. Corrupt backups are reported cleanly without throwing.
    ScreenViewModel buildConfigBackupsViewModel(
        std::string_view title = "Config Backups") const {
        return buildConfigBackupsView(listConfigBackupSummaries(), title);
    }

    // Loads summary counts for a single config backup snapshot inside config_backups/
    // without throwing on missing, invalid, or corrupt backups.
    // Returns std::nullopt when the backup name is empty/invalid or does not exist.
    std::optional<ConfigBackupInfo> loadConfigBackupSummary(
        std::string_view snapshotName) const {
        const std::string_view trimmed = trimAscii(snapshotName);
        if (trimmed.empty()) {
            return std::nullopt;
        }
        try {
            profile::SandboxRoot::validateComponent(trimmed);
        } catch (const std::exception&) {
            return std::nullopt;
        }
        ConfigBackupInfo info;
        info.name = std::string(trimmed);
        try {
            auto loaded = store_.loadConfigBackup(trimmed);
            if (!loaded.has_value()) {
                return std::nullopt;
            }
            const auto sum = loaded->summary();
            info.activeSettingCount = sum.activeSettingCount;
            info.activeBindCount = sum.activeBindCount;
            info.activeLayoutCount = sum.activeLayoutCount;
            info.commentCount = sum.commentCount;
            info.valid = true;
        } catch (const std::exception& ex) {
            info.valid = false;
            info.error = ex.what();
        }
        return info;
    }

    // Loads summary counts for live sandbox config.cfg without throwing on
    // missing or corrupt files.
    ConfigBackupInfo loadConfigSummary() const {
        ConfigBackupInfo info;
        info.name = std::string(profile::kConfigFileName);
        try {
            const auto loaded = store_.loadConfig();
            const auto sum = loaded.summary();
            info.activeSettingCount = sum.activeSettingCount;
            info.activeBindCount = sum.activeBindCount;
            info.activeLayoutCount = sum.activeLayoutCount;
            info.commentCount = sum.commentCount;
            info.valid = true;
        } catch (const std::exception& ex) {
            info.valid = false;
            info.error = ex.what();
        }
        return info;
    }

    // Formats a renderer-agnostic summary view model for live config.cfg or a
    // saved config backup snapshot.
    static ScreenViewModel formatConfigSummaryViewModel(
        const ConfigBackupInfo& info,
        std::string_view screenKey,
        std::string_view title,
        std::string_view fileSummaryLine) {
        ScreenViewModel vm;
        vm.screenId = ScreenId::MainMenu;
        const std::string_view trimmedKey = trimAscii(screenKey);
        vm.screenKey = trimmedKey.empty() ? std::string("config_summary") : std::string(trimmedKey);
        const std::string_view trimmedTitle = trimAscii(title);
        if (trimmedTitle.empty()) {
            vm.title = trimmedKey == "config_backup_summary"
                           ? std::string("Config Backup Summary")
                           : std::string("Config Summary");
        } else {
            vm.title = std::string(trimmedTitle);
        }
        const std::string_view trimmedFileLine = trimAscii(fileSummaryLine);
        if (!trimmedFileLine.empty()) {
            vm.summaryLines.push_back(std::string(trimmedFileLine));
        }
        if (info.valid) {
            vm.summaryLines.push_back("Status: Valid");
            auto addCountRow = [&](std::string id, std::string label, std::size_t count) {
                ScreenRow row;
                row.id = std::move(id);
                row.title = std::move(label);
                row.value = std::to_string(count);
                vm.rows.push_back(std::move(row));
            };
            addCountRow("active_settings", "Active settings", info.activeSettingCount);
            addCountRow("active_binds", "Active binds", info.activeBindCount);
            addCountRow("active_layouts", "Active layouts", info.activeLayoutCount);
            if (info.commentCount > 0u) {
                addCountRow("comments", "Comments", info.commentCount);
            }
        } else {
            const std::string_view trimmedErr = trimAscii(info.error);
            const std::string err = trimmedErr.empty()
                                        ? std::string("Invalid config")
                                        : std::string(trimmedErr);
            vm.summaryLines.push_back("Status: Corrupt");
            ScreenRow errRow;
            errRow.id = "error";
            errRow.title = trimmedKey == "config_backup_summary" ? "Corrupt backup"
                                                                 : "Corrupt config";
            errRow.subtitle = err;
            errRow.badge = "Corrupt";
            errRow.locked = true;
            errRow.lockReason = err;
            vm.rows.push_back(std::move(errRow));
        }
        ScreenAction backAction;
        backAction.id = "back";
        backAction.label = "Back";
        backAction.enabled = true;
        backAction.targetScreen = ScreenId::MainMenu;
        backAction.tooltip = std::string(kReturnToMainMenuTip);
        vm.actions.push_back(std::move(backAction));
        return vm;
    }

    // Builds a renderer-agnostic summary view model for live sandbox config.cfg
    // without throwing on missing or corrupt files.
    ScreenViewModel buildConfigSummaryViewModel(
        std::string_view title = "Config Summary") const {
        const ConfigBackupInfo info = loadConfigSummary();
        return formatConfigSummaryViewModel(info, "config_summary", title,
                                            "File: " + info.name);
    }

    // Builds a renderer-agnostic summary view model for a single config backup snapshot.
    // Returns std::nullopt if the backup name is invalid or the backup does not exist.
    std::optional<ScreenViewModel> buildConfigBackupSummaryViewModel(
        std::string_view snapshotName) const {
        const auto info = loadConfigBackupSummary(snapshotName);
        if (!info.has_value()) {
            return std::nullopt;
        }
        return formatConfigSummaryViewModel(*info, "config_backup_summary", info->name,
                                            "Backup: " + info->name + ".cfg");
    }

    // Loads live sandbox config.cfg without throwing.
    // Returns std::nullopt if config.cfg cannot be parsed or read.
    std::optional<profile::GameConfig> loadConfig() const {
        try {
            return store_.loadConfig();
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }

    // Loads a saved config backup snapshot without throwing.
    // Returns std::nullopt if the backup name is empty/invalid, missing, or corrupt.
    std::optional<profile::GameConfig> loadConfigBackup(
        std::string_view snapshotName) const {
        const std::string_view trimmed = trimAscii(snapshotName);
        if (trimmed.empty()) {
            return std::nullopt;
        }
        try {
            return store_.loadConfigBackup(trimmed);
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }

    // Builds a unified diff view model comparing sandbox config.cfg against a saved backup.
    // Returns std::nullopt if the backup is missing, invalid, or unreadable.
    std::optional<ScreenViewModel> buildConfigBackupDiffViewModel(
        std::string_view snapshotName) const {
        const std::string_view trimmed = trimAscii(snapshotName);
        const auto backup = loadConfigBackup(trimmed);
        if (!backup.has_value()) {
            return std::nullopt;
        }
        return buildConfigDiffViewModel(*backup,
                                        "Config Differences vs " + std::string(trimmed));
    }

    // Builds a unified diff view model comparing two saved config backup snapshots inside
    // config_backups/ without throwing on missing, invalid, or corrupt snapshots.
    // Returns std::nullopt if either snapshot name is invalid/missing or cannot be parsed.
    std::optional<ScreenViewModel> buildConfigBackupsDiffViewModel(
        std::string_view baseSnapshot,
        std::string_view otherSnapshot) const {
        const std::string_view trimmedBase = trimAscii(baseSnapshot);
        const std::string_view trimmedOther = trimAscii(otherSnapshot);
        const auto base = loadConfigBackup(trimmedBase);
        const auto other = loadConfigBackup(trimmedOther);
        if (!base.has_value() || !other.has_value()) {
            return std::nullopt;
        }
        return formatConfigDiffViewModel(*base, *other,
                                         "Config Backup Differences: " +
                                             std::string(trimmedBase) + " vs " +
                                             std::string(trimmedOther));
    }

    // Builds a unified diff view model comparing verified cvar defaults and
    // authentic layout defaults (kAuthenticLayouts) against a saved config backup
    // inside config_backups/ without throwing on missing, invalid, or corrupt snapshots.
    std::optional<ScreenViewModel> buildConfigBackupDefaultsDiffViewModel(
        std::string_view snapshotName) const {
        const std::string_view trimmed = trimAscii(snapshotName);
        const auto backup = loadConfigBackup(trimmed);
        if (!backup.has_value()) {
            return std::nullopt;
        }
        return formatConfigDefaultsDiffViewModel(*backup,
                                                 "Config Backup Differences From Defaults: " +
                                                     std::string(trimmed));
    }

    // Atomically merges active `set`, `bind`, and `layout` records from a saved backup
    // into sandbox config.cfg.
    TransitionResult mergeConfigFromBackup(std::string_view snapshotName,
                                           bool overwriteExisting = true) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmed = trimAscii(snapshotName);
        if (trimmed.empty()) {
            return failAndTrace(cur, cur, "merge_config", trimmed,
                                "backup name must not be empty");
        }
        std::optional<profile::GameConfig> backup;
        try {
            backup = store_.loadConfigBackup(trimmed);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "merge_config", trimmed, ex.what());
        }
        if (!backup.has_value()) {
            return failAndTrace(cur, cur, "merge_config", trimmed,
                                "config backup not found: " + std::string(trimmed));
        }
        return mergeConfigFrom(*backup, overwriteExisting);
    }

    // Sets a `set <key> "<value>"` record in sandbox config.cfg while preserving
    // `bind`, `layout`, and other `set` records.
    TransitionResult setSetting(std::string_view key, std::string_view value) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedKey = trimAscii(key);
        if (trimmedKey.empty()) {
            return failAndTrace(cur, cur, "set_setting", trimmedKey,
                                "setting key must not be empty");
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            profile::upsertSetRecord(cfg.script, trimmedKey, value, true);
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "set_setting", trimmedKey, ex.what());
        }
        lastStatus_ = "Set " + std::string(trimmedKey) + " to " + std::string(value);
        recordTrace(cur, cur, "set_setting", trimmedKey, true, lastStatus_);
        return TransitionResult::success();
    }

    // Copies the active `set` record from <srcKey> to <dstKey> in sandbox config.cfg.
    TransitionResult copySetting(std::string_view srcKey, std::string_view dstKey) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedSrc = trimAscii(srcKey);
        const std::string_view trimmedDst = trimAscii(dstKey);
        if (trimmedSrc.empty() || trimmedDst.empty()) {
            return failAndTrace(cur, cur, "copy_setting", trimmedSrc,
                                "both source and destination setting keys must not be empty");
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            if (!cfg.copySetting(trimmedSrc, trimmedDst)) {
                return failAndTrace(cur, cur, "copy_setting", trimmedSrc,
                                    "setting not found: " + std::string(trimmedSrc));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "copy_setting", trimmedSrc, ex.what());
        }
        lastStatus_ = "Copied setting " + std::string(trimmedSrc) + " to " + std::string(trimmedDst);
        recordTrace(cur, cur, "copy_setting", trimmedDst, true, lastStatus_);
        return TransitionResult::success();
    }

    // Removes all `set` records from sandbox config.cfg while preserving `bind` and `layout`.
    TransitionResult clearSettings() {
        const ScreenId cur = flow_.currentScreen();
        profile::GameConfig cfg;
        std::size_t removed = 0;
        try {
            cfg = store_.loadConfig();
            removed = cfg.clearSettings();
            if (removed > 0) {
                store_.saveConfig(cfg);
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "clear_settings", {}, ex.what());
        }
        lastStatus_ = removed == 0 ? "No settings to clear"
                                   : ("Cleared " + std::to_string(removed) + " setting(s)");
        recordTrace(cur, cur, "clear_settings", {}, true, lastStatus_);
        return TransitionResult::success();
    }

    // Returns unique active `set` keys in sandbox config.cfg beginning with <prefix>.
    std::vector<std::string> settingKeysWithPrefix(std::string_view prefix) const {
        try {
            return store_.loadConfig().settingKeysWithPrefix(trimAscii(prefix));
        } catch (const std::exception&) {
            return {};
        }
    }

    // Removes all `set` records whose keys begin with <prefix> from sandbox config.cfg.
    TransitionResult removeSettingsWithPrefix(std::string_view prefix) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedPrefix = trimAscii(prefix);
        if (trimmedPrefix.empty()) {
            return failAndTrace(cur, cur, "remove_settings_prefix", trimmedPrefix,
                                "setting prefix must not be empty");
        }
        profile::GameConfig cfg;
        std::size_t removed = 0;
        try {
            cfg = store_.loadConfig();
            removed = cfg.removeSettingsWithPrefix(trimmedPrefix);
            if (removed == 0) {
                return failAndTrace(cur, cur, "remove_settings_prefix", trimmedPrefix,
                                    "no settings found with prefix: " + std::string(trimmedPrefix));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "remove_settings_prefix", trimmedPrefix, ex.what());
        }
        lastStatus_ = "Removed " + std::to_string(removed) +
                      " setting(s) with prefix " + std::string(trimmedPrefix);
        recordTrace(cur, cur, "remove_settings_prefix", trimmedPrefix, true, lastStatus_);
        return TransitionResult::success();
    }

    // Moves the active `set` record from <oldKey> to <newKey> in sandbox config.cfg.
    TransitionResult renameSetting(std::string_view oldKey, std::string_view newKey) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedOld = trimAscii(oldKey);
        const std::string_view trimmedNew = trimAscii(newKey);
        if (trimmedOld.empty() || trimmedNew.empty()) {
            return failAndTrace(cur, cur, "rename_setting", trimmedOld,
                                "both old and new setting keys must not be empty");
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            if (!cfg.renameSetting(trimmedOld, trimmedNew)) {
                return failAndTrace(cur, cur, "rename_setting", trimmedOld,
                                    "setting not found: " + std::string(trimmedOld));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "rename_setting", trimmedOld, ex.what());
        }
        lastStatus_ = "Renamed setting " + std::string(trimmedOld) + " to " + std::string(trimmedNew);
        recordTrace(cur, cur, "rename_setting", trimmedNew, true, lastStatus_);
        return TransitionResult::success();
    }

    // Swaps the active `set` records between <keyA> and <keyB> in sandbox config.cfg.
    TransitionResult swapSettings(std::string_view keyA, std::string_view keyB) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedA = trimAscii(keyA);
        const std::string_view trimmedB = trimAscii(keyB);
        if (trimmedA.empty() || trimmedB.empty()) {
            return failAndTrace(cur, cur, "swap_settings", trimmedA,
                                "both setting keys must not be empty");
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            if (!cfg.swapSettings(trimmedA, trimmedB)) {
                return failAndTrace(cur, cur, "swap_settings", trimmedA,
                                    "neither setting found: " + std::string(trimmedA) + ", " +
                                        std::string(trimmedB));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "swap_settings", trimmedA, ex.what());
        }
        lastStatus_ = "Swapped settings " + std::string(trimmedA) + " and " + std::string(trimmedB);
        recordTrace(cur, cur, "swap_settings", trimmedB, true, lastStatus_);
        return TransitionResult::success();
    }

    // Toggles a boolean integer `set` record in sandbox config.cfg (0/absent -> 1, else -> 0).
    TransitionResult toggleSettingBool(std::string_view key) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedKey = trimAscii(key);
        if (trimmedKey.empty()) {
            return failAndTrace(cur, cur, "toggle_setting", trimmedKey,
                                "setting key must not be empty");
        }
        profile::GameConfig cfg;
        bool nextVal = false;
        try {
            cfg = store_.loadConfig();
            nextVal = cfg.toggleSettingBool(trimmedKey);
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "toggle_setting", trimmedKey, ex.what());
        }
        lastStatus_ = "Toggled " + std::string(trimmedKey) + " to " + (nextVal ? "1" : "0");
        recordTrace(cur, cur, "toggle_setting", trimmedKey, true, lastStatus_);
        return TransitionResult::success();
    }

    // Replaces all `set` entries whose value text equals <oldValue> with <newValue>.
    TransitionResult replaceSettingValue(std::string_view oldValue, std::string_view newValue) {
        const ScreenId cur = flow_.currentScreen();
        profile::GameConfig cfg;
        std::size_t replaced = 0;
        try {
            cfg = store_.loadConfig();
            replaced = cfg.replaceSettingValue(oldValue, newValue);
            if (replaced > 0) {
                store_.saveConfig(cfg);
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "replace_setting_value", oldValue, ex.what());
        }
        lastStatus_ = replaced == 0
                          ? ("No settings found with value: " + std::string(oldValue))
                          : ("Replaced " + std::to_string(replaced) + " setting value(s)");
        recordTrace(cur, cur, "replace_setting_value", newValue, true, lastStatus_);
        return TransitionResult::success();
    }

    // Resets a single verified config.cfg cvar to its default SettingsSnapshot
    // value while preserving all unrelated `set`, `bind`, and `layout` records.
    TransitionResult resetSingleSetting(std::string_view key) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedKey = trimAscii(key);
        if (trimmedKey.empty()) {
            return failAndTrace(cur, cur, "reset_setting", trimmedKey,
                                "setting key must not be empty");
        }
        profile::GameConfig defaultsCfg;
        profile::applySettingsSnapshot(defaultsCfg, SettingsSnapshot{});
        const auto defaultVal = profile::getLastSetValue(defaultsCfg.script, trimmedKey);
        if (!defaultVal.has_value()) {
            return failAndTrace(cur, cur, "reset_setting", trimmedKey,
                                "unknown or non-defaulted setting: " + std::string(trimmedKey));
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            const auto defaultInt = profile::getLastSetInt(defaultsCfg.script, trimmedKey);
            if (defaultInt.has_value()) {
                profile::upsertSetInt(cfg.script, trimmedKey, *defaultInt, false);
            } else {
                profile::upsertSetRecord(cfg.script, trimmedKey, *defaultVal, true);
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "reset_setting", trimmedKey, ex.what());
        }
        lastStatus_ = "Reset " + std::string(trimmedKey) + " to default";
        recordTrace(cur, cur, "reset_setting", trimmedKey, true, lastStatus_);
        return TransitionResult::success();
    }

    // Persists a `bind <key> "<primary>" "<secondary>"` record in sandbox config.cfg.
    TransitionResult setControlBind(std::string_view key,
                                    std::string_view primaryCommand,
                                    std::string_view secondaryCommand = {}) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedKey = trimAscii(key);
        const std::string_view trimmedPrimary = trimAscii(primaryCommand);
        const std::string_view trimmedSecondary = trimAscii(secondaryCommand);
        if (trimmedKey.empty()) {
            return failAndTrace(cur, cur, "set_bind", trimmedKey, "bind key must not be empty");
        }
        if (trimmedPrimary.empty()) {
            return failAndTrace(cur, cur, "set_bind", trimmedKey,
                                "bind primary command must not be empty");
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            cfg.setBind(trimmedKey, trimmedPrimary, trimmedSecondary);
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "set_bind", trimmedKey, ex.what());
        }
        lastStatus_ = "Bound " + std::string(trimmedKey) + " to " + std::string(trimmedPrimary);
        recordTrace(cur, cur, "set_bind", trimmedKey, true, lastStatus_);
        return TransitionResult::success();
    }

    // Removes all `bind` records for <key> from sandbox config.cfg.
    TransitionResult removeControlBind(std::string_view key) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedKey = trimAscii(key);
        if (trimmedKey.empty()) {
            return failAndTrace(cur, cur, "remove_bind", trimmedKey, "bind key must not be empty");
        }
        profile::GameConfig cfg;
        bool removed = false;
        try {
            cfg = store_.loadConfig();
            removed = cfg.removeBind(trimmedKey);
            if (!removed) {
                return failAndTrace(cur, cur, "remove_bind", trimmedKey,
                                    "bind not found for key: " + std::string(trimmedKey));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "remove_bind", trimmedKey, ex.what());
        }
        lastStatus_ = "Unbound key " + std::string(trimmedKey);
        recordTrace(cur, cur, "remove_bind", trimmedKey, true, lastStatus_);
        return TransitionResult::success();
    }

    // Removes all `bind` records from sandbox config.cfg while preserving cvars.
    TransitionResult clearControlBinds() {
        const ScreenId cur = flow_.currentScreen();
        profile::GameConfig cfg;
        std::size_t removed = 0;
        try {
            cfg = store_.loadConfig();
            removed = cfg.clearBinds();
            if (removed > 0) {
                store_.saveConfig(cfg);
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "clear_binds", {}, ex.what());
        }
        lastStatus_ = removed == 0 ? "No key binds to clear"
                                   : ("Cleared " + std::to_string(removed) + " key bind(s)");
        recordTrace(cur, cur, "clear_binds", {}, true, lastStatus_);
        return TransitionResult::success();
    }

    // Removes all bindings referencing <command> from sandbox config.cfg while
    // preserving unrelated binds and cvars.
    TransitionResult unbindControlCommand(std::string_view command) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedCmd = trimAscii(command);
        if (trimmedCmd.empty()) {
            return failAndTrace(cur, cur, "unbind_command", trimmedCmd,
                                "command must not be empty");
        }
        profile::GameConfig cfg;
        std::size_t changed = 0;
        try {
            cfg = store_.loadConfig();
            changed = cfg.unbindCommand(trimmedCmd);
            if (changed > 0) {
                store_.saveConfig(cfg);
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "unbind_command", trimmedCmd, ex.what());
        }
        lastStatus_ = changed == 0
                          ? ("No key binds found for " + std::string(trimmedCmd))
                          : ("Unbound " + std::string(trimmedCmd) + " (" +
                             std::to_string(changed) + " bind(s) updated)");
        recordTrace(cur, cur, "unbind_command", trimmedCmd, true, lastStatus_);
        return TransitionResult::success();
    }

    // Replaces all occurrences of <oldCommand> with <newCommand> across bind
    // primary and secondary command slots in sandbox config.cfg.
    TransitionResult replaceControlCommand(std::string_view oldCommand,
                                           std::string_view newCommand) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedOld = trimAscii(oldCommand);
        const std::string_view trimmedNew = trimAscii(newCommand);
        if (trimmedOld.empty() || trimmedNew.empty()) {
            return failAndTrace(cur, cur, "replace_bind_command", trimmedOld,
                                "both old and new commands must not be empty");
        }
        profile::GameConfig cfg;
        std::size_t replaced = 0;
        try {
            cfg = store_.loadConfig();
            replaced = cfg.replaceBindCommand(trimmedOld, trimmedNew);
            if (replaced > 0) {
                store_.saveConfig(cfg);
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "replace_bind_command", trimmedOld, ex.what());
        }
        lastStatus_ = replaced == 0
                          ? ("No key binds found for " + std::string(trimmedOld))
                          : ("Replaced " + std::string(trimmedOld) + " with " +
                             std::string(trimmedNew) + " (" + std::to_string(replaced) +
                             " slot(s) updated)");
        recordTrace(cur, cur, "replace_bind_command", trimmedNew, true, lastStatus_);
        return TransitionResult::success();
    }

    // Copies the binding from <srcKey> to <dstKey> inside sandbox config.cfg.
    TransitionResult copyControlBind(std::string_view srcKey, std::string_view dstKey) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedSrc = trimAscii(srcKey);
        const std::string_view trimmedDst = trimAscii(dstKey);
        if (trimmedSrc.empty() || trimmedDst.empty()) {
            return failAndTrace(cur, cur, "copy_bind", trimmedSrc,
                                "both source and destination bind keys must not be empty");
        }
        profile::GameConfig cfg;
        bool copied = false;
        try {
            cfg = store_.loadConfig();
            copied = cfg.copyBindKey(trimmedSrc, trimmedDst);
            if (!copied) {
                return failAndTrace(cur, cur, "copy_bind", trimmedSrc,
                                    "bind not found for key: " + std::string(trimmedSrc));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "copy_bind", trimmedSrc, ex.what());
        }
        lastStatus_ = "Copied bind " + std::string(trimmedSrc) + " to " + std::string(trimmedDst);
        recordTrace(cur, cur, "copy_bind", trimmedDst, true, lastStatus_);
        return TransitionResult::success();
    }

    // Moves the binding for <oldKey> to <newKey> inside sandbox config.cfg.
    TransitionResult remapControlBind(std::string_view oldKey, std::string_view newKey) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedOld = trimAscii(oldKey);
        const std::string_view trimmedNew = trimAscii(newKey);
        if (trimmedOld.empty() || trimmedNew.empty()) {
            return failAndTrace(cur, cur, "remap_bind", trimmedOld,
                                "both old and new bind keys must not be empty");
        }
        profile::GameConfig cfg;
        bool remapped = false;
        try {
            cfg = store_.loadConfig();
            remapped = cfg.remapBindKey(trimmedOld, trimmedNew);
            if (!remapped) {
                return failAndTrace(cur, cur, "remap_bind", trimmedOld,
                                    "bind not found for key: " + std::string(trimmedOld));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "remap_bind", trimmedOld, ex.what());
        }
        lastStatus_ = "Remapped " + std::string(trimmedOld) + " to " + std::string(trimmedNew);
        recordTrace(cur, cur, "remap_bind", trimmedNew, true, lastStatus_);
        return TransitionResult::success();
    }

    // Swaps the bindings for <keyA> and <keyB> inside sandbox config.cfg.
    TransitionResult swapControlBinds(std::string_view keyA, std::string_view keyB) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedA = trimAscii(keyA);
        const std::string_view trimmedB = trimAscii(keyB);
        if (trimmedA.empty() || trimmedB.empty()) {
            return failAndTrace(cur, cur, "swap_binds", trimmedA,
                                "both bind keys must not be empty");
        }
        profile::GameConfig cfg;
        bool swapped = false;
        try {
            cfg = store_.loadConfig();
            swapped = cfg.swapBindKeys(trimmedA, trimmedB);
            if (!swapped) {
                return failAndTrace(cur, cur, "swap_binds", trimmedA,
                                    "no binds found for keys: " + std::string(trimmedA) + ", " +
                                        std::string(trimmedB));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "swap_binds", trimmedA, ex.what());
        }
        lastStatus_ = "Swapped binds " + std::string(trimmedA) + " and " + std::string(trimmedB);
        recordTrace(cur, cur, "swap_binds", trimmedB, true, lastStatus_);
        return TransitionResult::success();
    }

    // Loads active `layout <mode> <target> <screenRef>` directives from sandbox
    // config.cfg (empty on missing/corrupt config).
    // Binary citations (_local_disasm/strings_gameplay.txt):
    //   0x005F0269  "layout s screen:mainmenu mainmenu.scr"
    //   0x005F1200  "layout h create_hunter screens.scr:confirmdeletehunter"
    //   0x005F7888  "layout sm dialog:entername screens.scr:GetHunterName"
    std::vector<profile::LayoutRecord> activeLayouts() const {
        try {
            return store_.loadConfig().layouts();
        } catch (const std::exception&) {
            return {};
        }
    }

    // Returns the active (last-wins) `layout` directive for <target> from sandbox
    // config.cfg (nullopt on missing/corrupt config).
    std::optional<profile::LayoutRecord> layoutForTarget(std::string_view target) const {
        const std::string_view trimmedTarget = trimAscii(target);
        if (trimmedTarget.empty()) {
            return std::nullopt;
        }
        try {
            return store_.loadConfig().layoutForTarget(trimmedTarget);
        } catch (const std::exception&) {
            return std::nullopt;
        }
    }

    // Returns the number of unique active `layout` directives in sandbox config.cfg.
    std::size_t layoutCount() const {
        return activeLayouts().size();
    }

    // Persists a `layout <mode> <target> <screenRef>` directive in sandbox config.cfg.
    TransitionResult setLayoutDirective(std::string_view mode,
                                        std::string_view target,
                                        std::string_view screenRef) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedMode = trimAscii(mode);
        const std::string_view trimmedTarget = trimAscii(target);
        const std::string_view trimmedScreenRef = trimAscii(screenRef);
        if (trimmedMode.empty()) {
            return failAndTrace(cur, cur, "set_layout", trimmedTarget,
                                "layout mode must not be empty");
        }
        if (trimmedTarget.empty()) {
            return failAndTrace(cur, cur, "set_layout", trimmedTarget,
                                "layout target must not be empty");
        }
        if (trimmedScreenRef.empty()) {
            return failAndTrace(cur, cur, "set_layout", trimmedTarget,
                                "layout screenRef must not be empty");
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            cfg.setLayout(trimmedMode, trimmedTarget, trimmedScreenRef, false);
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "set_layout", trimmedTarget, ex.what());
        }
        lastStatus_ = "Set layout " + std::string(trimmedTarget) + " (" +
                      std::string(trimmedMode) + " " + std::string(trimmedScreenRef) + ")";
        recordTrace(cur, cur, "set_layout", trimmedTarget, true, lastStatus_);
        return TransitionResult::success();
    }

    // Removes all `layout` directives for <target> from sandbox config.cfg.
    TransitionResult removeLayoutDirective(std::string_view target) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedTarget = trimAscii(target);
        if (trimmedTarget.empty()) {
            return failAndTrace(cur, cur, "remove_layout", trimmedTarget,
                                "layout target must not be empty");
        }
        profile::GameConfig cfg;
        bool removed = false;
        try {
            cfg = store_.loadConfig();
            removed = cfg.removeLayout(trimmedTarget);
            if (!removed) {
                return failAndTrace(cur, cur, "remove_layout", trimmedTarget,
                                    "layout not found for target: " +
                                        std::string(trimmedTarget));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "remove_layout", trimmedTarget, ex.what());
        }
        lastStatus_ = "Removed layout for " + std::string(trimmedTarget);
        recordTrace(cur, cur, "remove_layout", trimmedTarget, true, lastStatus_);
        return TransitionResult::success();
    }

    // Removes all `layout` directives from sandbox config.cfg while preserving `set`/`bind`.
    TransitionResult clearLayoutDirectives() {
        const ScreenId cur = flow_.currentScreen();
        profile::GameConfig cfg;
        std::size_t removed = 0;
        try {
            cfg = store_.loadConfig();
            removed = cfg.clearLayouts();
            if (removed > 0) {
                store_.saveConfig(cfg);
            }
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "clear_layouts", {}, ex.what());
        }
        lastStatus_ = removed == 0 ? "No layout directives to clear"
                                   : ("Cleared " + std::to_string(removed) +
                                      " layout directive(s)");
        recordTrace(cur, cur, "clear_layouts", {}, true, lastStatus_);
        return TransitionResult::success();
    }

    // Returns true if sandbox config.cfg contains a `layout` directive for <target>.
    bool hasLayoutTarget(std::string_view target) const {
        const std::string_view trimmedTarget = trimAscii(target);
        if (trimmedTarget.empty()) {
            return false;
        }
        return layoutForTarget(trimmedTarget).has_value();
    }

    // Returns unique active layout targets whose last-wins directive uses <mode>.
    std::vector<std::string> layoutTargetsForMode(std::string_view mode) const {
        const std::string_view trimmedMode = trimAscii(mode);
        if (trimmedMode.empty()) {
            return {};
        }
        try {
            return store_.loadConfig().targetsForLayoutMode(trimmedMode);
        } catch (const std::exception&) {
            return {};
        }
    }

    // Returns unique active layout targets whose last-wins directive uses <screenRef>.
    std::vector<std::string> layoutTargetsForScreenRef(std::string_view screenRef) const {
        const std::string_view trimmedScreenRef = trimAscii(screenRef);
        if (trimmedScreenRef.empty()) {
            return {};
        }
        try {
            return store_.loadConfig().targetsForLayoutScreenRef(trimmedScreenRef);
        } catch (const std::exception&) {
            return {};
        }
    }

    // Updates the mode of an existing `layout` directive for <target> in sandbox
    // config.cfg while preserving its screenRef and quoting style.
    TransitionResult setLayoutMode(std::string_view target, std::string_view newMode) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedTarget = trimAscii(target);
        const std::string_view trimmedMode = trimAscii(newMode);
        if (trimmedTarget.empty()) {
            return failAndTrace(cur, cur, "set_layout_mode", trimmedTarget,
                                "layout target must not be empty");
        }
        if (trimmedMode.empty()) {
            return failAndTrace(cur, cur, "set_layout_mode", trimmedTarget,
                                "layout mode must not be empty");
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            if (!cfg.setLayoutMode(trimmedTarget, trimmedMode)) {
                return failAndTrace(cur, cur, "set_layout_mode", trimmedTarget,
                                    "layout not found for target: " +
                                        std::string(trimmedTarget));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "set_layout_mode", trimmedTarget, ex.what());
        }
        lastStatus_ = "Set layout mode for " + std::string(trimmedTarget) + " to " +
                      std::string(trimmedMode);
        recordTrace(cur, cur, "set_layout_mode", trimmedTarget, true, lastStatus_);
        return TransitionResult::success();
    }

    // Returns unique active layout modes in script order (last-wins per target).
    std::vector<std::string> layoutModes() const {
        try {
            return store_.loadConfig().layoutModes();
        } catch (const std::exception&) {
            return {};
        }
    }

    // Returns unique active layout screenRefs in script order (last-wins per target).
    std::vector<std::string> layoutScreenRefs() const {
        try {
            return store_.loadConfig().layoutScreenRefs();
        } catch (const std::exception&) {
            return {};
        }
    }

    // Updates the screenRef of an existing `layout` directive for <target> in
    // sandbox config.cfg while preserving its mode.
    TransitionResult setLayoutScreenRef(std::string_view target,
                                        std::string_view newScreenRef) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedTarget = trimAscii(target);
        const std::string_view trimmedScreenRef = trimAscii(newScreenRef);
        if (trimmedTarget.empty()) {
            return failAndTrace(cur, cur, "set_layout_screen", trimmedTarget,
                                "layout target must not be empty");
        }
        if (trimmedScreenRef.empty()) {
            return failAndTrace(cur, cur, "set_layout_screen", trimmedTarget,
                                "layout screenRef must not be empty");
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            if (!cfg.setLayoutScreenRef(trimmedTarget, trimmedScreenRef, false)) {
                return failAndTrace(cur, cur, "set_layout_screen", trimmedTarget,
                                    "layout not found for target: " +
                                        std::string(trimmedTarget));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "set_layout_screen", trimmedTarget, ex.what());
        }
        lastStatus_ = "Set layout screenRef for " + std::string(trimmedTarget) + " to " +
                      std::string(trimmedScreenRef);
        recordTrace(cur, cur, "set_layout_screen", trimmedTarget, true, lastStatus_);
        return TransitionResult::success();
    }

    // Copies the active `layout` directive for <sourceTarget> to <destTarget>
    // in sandbox config.cfg.
    TransitionResult copyLayoutDirective(std::string_view sourceTarget,
                                         std::string_view destTarget) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedSource = trimAscii(sourceTarget);
        const std::string_view trimmedDest = trimAscii(destTarget);
        if (trimmedSource.empty()) {
            return failAndTrace(cur, cur, "copy_layout", trimmedSource,
                                "layout source target must not be empty");
        }
        if (trimmedDest.empty()) {
            return failAndTrace(cur, cur, "copy_layout", trimmedDest,
                                "layout destination target must not be empty");
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            if (!cfg.copyLayout(trimmedSource, trimmedDest)) {
                return failAndTrace(cur, cur, "copy_layout", trimmedSource,
                                    "layout not found for target: " +
                                        std::string(trimmedSource));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "copy_layout", trimmedSource, ex.what());
        }
        lastStatus_ = "Copied layout from " + std::string(trimmedSource) + " to " +
                      std::string(trimmedDest);
        recordTrace(cur, cur, "copy_layout", trimmedDest, true, lastStatus_);
        return TransitionResult::success();
    }

    // Moves the active `layout` directive from <oldTarget> to <newTarget> in
    // sandbox config.cfg.
    TransitionResult remapLayoutTarget(std::string_view oldTarget,
                                       std::string_view newTarget) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedOld = trimAscii(oldTarget);
        const std::string_view trimmedNew = trimAscii(newTarget);
        if (trimmedOld.empty()) {
            return failAndTrace(cur, cur, "remap_layout", trimmedOld,
                                "layout old target must not be empty");
        }
        if (trimmedNew.empty()) {
            return failAndTrace(cur, cur, "remap_layout", trimmedNew,
                                "layout new target must not be empty");
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            if (!cfg.remapLayoutTarget(trimmedOld, trimmedNew)) {
                return failAndTrace(cur, cur, "remap_layout", trimmedOld,
                                    "layout not found for target: " +
                                        std::string(trimmedOld));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "remap_layout", trimmedOld, ex.what());
        }
        lastStatus_ = "Remapped layout from " + std::string(trimmedOld) + " to " +
                      std::string(trimmedNew);
        recordTrace(cur, cur, "remap_layout", trimmedNew, true, lastStatus_);
        return TransitionResult::success();
    }

    // Swaps the active `layout` directives between <targetA> and <targetB> in
    // sandbox config.cfg.
    TransitionResult swapLayoutTargets(std::string_view targetA,
                                       std::string_view targetB) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedA = trimAscii(targetA);
        const std::string_view trimmedB = trimAscii(targetB);
        if (trimmedA.empty()) {
            return failAndTrace(cur, cur, "swap_layouts", trimmedA,
                                "layout targetA must not be empty");
        }
        if (trimmedB.empty()) {
            return failAndTrace(cur, cur, "swap_layouts", trimmedB,
                                "layout targetB must not be empty");
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            if (!cfg.swapLayoutTargets(trimmedA, trimmedB)) {
                return failAndTrace(cur, cur, "swap_layouts", trimmedA,
                                    "neither layout target found: " +
                                        std::string(trimmedA) + ", " +
                                        std::string(trimmedB));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "swap_layouts", trimmedA, ex.what());
        }
        lastStatus_ = "Swapped layouts " + std::string(trimmedA) + " <-> " +
                      std::string(trimmedB);
        recordTrace(cur, cur, "swap_layouts", trimmedA, true, lastStatus_);
        return TransitionResult::success();
    }

    // Returns true if any active `layout` directive in sandbox config.cfg
    // references <screenRef>.
    bool isScreenRefUsed(std::string_view screenRef) const {
        const std::string_view trimmedScreenRef = trimAscii(screenRef);
        if (trimmedScreenRef.empty()) {
            return false;
        }
        try {
            return store_.loadConfig().isScreenRefUsed(trimmedScreenRef);
        } catch (const std::exception&) {
            return false;
        }
    }

    // Returns the count of active `layout` directives referencing <screenRef>.
    std::size_t countLayoutsForScreenRef(std::string_view screenRef) const {
        const std::string_view trimmedScreenRef = trimAscii(screenRef);
        if (trimmedScreenRef.empty()) {
            return 0;
        }
        try {
            return store_.loadConfig().countLayoutsForScreenRef(trimmedScreenRef);
        } catch (const std::exception&) {
            return 0;
        }
    }

    // Returns the count of active `layout` directives matching <mode>.
    std::size_t countLayoutsForMode(std::string_view mode) const {
        const std::string_view trimmedMode = trimAscii(mode);
        if (trimmedMode.empty()) {
            return 0;
        }
        try {
            return store_.loadConfig().countLayoutsForMode(trimmedMode);
        } catch (const std::exception&) {
            return 0;
        }
    }

    // Replaces all occurrences of <oldScreenRef> with <newScreenRef> across
    // `layout` directives in sandbox config.cfg.
    TransitionResult replaceLayoutScreenRef(std::string_view oldScreenRef,
                                            std::string_view newScreenRef) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedOld = trimAscii(oldScreenRef);
        const std::string_view trimmedNew = trimAscii(newScreenRef);
        if (trimmedOld.empty()) {
            return failAndTrace(cur, cur, "replace_layout_screen", trimmedOld,
                                "layout old screenRef must not be empty");
        }
        if (trimmedNew.empty()) {
            return failAndTrace(cur, cur, "replace_layout_screen", trimmedNew,
                                "layout new screenRef must not be empty");
        }
        profile::GameConfig cfg;
        std::size_t updated = 0;
        try {
            cfg = store_.loadConfig();
            updated = cfg.replaceLayoutScreenRef(trimmedOld, trimmedNew, false);
            if (updated == 0) {
                return failAndTrace(cur, cur, "replace_layout_screen", trimmedOld,
                                    "no layouts found for screenRef: " +
                                        std::string(trimmedOld));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "replace_layout_screen", trimmedOld,
                                ex.what());
        }
        lastStatus_ = "Replaced " + std::to_string(updated) +
                      " layout screenRef(s) " + std::string(trimmedOld) +
                      " -> " + std::string(trimmedNew);
        recordTrace(cur, cur, "replace_layout_screen", trimmedNew, true,
                    lastStatus_);
        return TransitionResult::success();
    }

    // Replaces all occurrences of <oldMode> with <newMode> across `layout`
    // directives in sandbox config.cfg.
    TransitionResult replaceLayoutMode(std::string_view oldMode,
                                       std::string_view newMode) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedOld = trimAscii(oldMode);
        const std::string_view trimmedNew = trimAscii(newMode);
        if (trimmedOld.empty()) {
            return failAndTrace(cur, cur, "replace_layout_mode", trimmedOld,
                                "layout old mode must not be empty");
        }
        if (trimmedNew.empty()) {
            return failAndTrace(cur, cur, "replace_layout_mode", trimmedNew,
                                "layout new mode must not be empty");
        }
        profile::GameConfig cfg;
        std::size_t updated = 0;
        try {
            cfg = store_.loadConfig();
            updated = cfg.replaceLayoutMode(trimmedOld, trimmedNew);
            if (updated == 0) {
                return failAndTrace(cur, cur, "replace_layout_mode", trimmedOld,
                                    "no layouts found for mode: " +
                                        std::string(trimmedOld));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "replace_layout_mode", trimmedOld, ex.what());
        }
        lastStatus_ = "Replaced " + std::to_string(updated) +
                      " layout mode(s) " + std::string(trimmedOld) + " -> " +
                      std::string(trimmedNew);
        recordTrace(cur, cur, "replace_layout_mode", trimmedNew, true, lastStatus_);
        return TransitionResult::success();
    }

    // Toggles the active `layout` mode for <target> between "s" (show) and "h"
    // (hide) in sandbox config.cfg.
    TransitionResult toggleLayoutMode(std::string_view target) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedTarget = trimAscii(target);
        if (trimmedTarget.empty()) {
            return failAndTrace(cur, cur, "toggle_layout_mode", trimmedTarget,
                                "layout target must not be empty");
        }
        profile::GameConfig cfg;
        std::string newMode;
        try {
            cfg = store_.loadConfig();
            const auto existing = cfg.layoutForTarget(trimmedTarget);
            if (!existing.has_value()) {
                return failAndTrace(cur, cur, "toggle_layout_mode", trimmedTarget,
                                    "layout not found for target: " +
                                        std::string(trimmedTarget));
            }
            if (!cfg.toggleLayoutMode(trimmedTarget)) {
                return failAndTrace(cur, cur, "toggle_layout_mode", trimmedTarget,
                                    "layout mode is not toggleable (expected 's' or 'h'): " +
                                        existing->mode);
            }
            newMode = cfg.layoutForTarget(trimmedTarget)->mode;
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "toggle_layout_mode", trimmedTarget, ex.what());
        }
        lastStatus_ = "Toggled layout mode for " + std::string(trimmedTarget) + " to " +
                      newMode;
        recordTrace(cur, cur, "toggle_layout_mode", trimmedTarget, true, lastStatus_);
        return TransitionResult::success();
    }

    // Restores an authentic `layout <mode> <target> <screenRef>` directive from
    // `kAuthenticLayouts` into sandbox config.cfg.
    TransitionResult restoreAuthenticLayout(std::string_view target) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedTarget = trimAscii(target);
        if (trimmedTarget.empty()) {
            return failAndTrace(cur, cur, "restore_layout", trimmedTarget,
                                "layout target must not be empty");
        }
        const AuthenticLayoutEntry* entry = findAuthenticLayout(trimmedTarget);
        if (entry == nullptr) {
            return failAndTrace(cur, cur, "restore_layout", trimmedTarget,
                                "unknown authentic layout target: " +
                                    std::string(trimmedTarget));
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            cfg.setLayout(entry->mode, entry->target, entry->screenRef, false);
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "restore_layout", trimmedTarget, ex.what());
        }
        lastStatus_ = "Restored authentic layout for " + std::string(entry->target) +
                      " (" + std::string(entry->mode) + " " +
                      std::string(entry->screenRef) + ")";
        recordTrace(cur, cur, "restore_layout", trimmedTarget, true, lastStatus_);
        return TransitionResult::success();
    }

    // Seeds all authentic default `layout` directives from `kAuthenticLayouts`
    // into sandbox config.cfg while preserving existing `set` and `bind` entries.
    TransitionResult seedAuthenticLayouts() {
        const ScreenId cur = flow_.currentScreen();
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
            for (const auto& entry : kAuthenticLayouts) {
                cfg.setLayout(entry.mode, entry.target, entry.screenRef, false);
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "seed_layouts", {}, ex.what());
        }
        lastStatus_ = "Seeded " + std::to_string(kAuthenticLayouts.size()) +
                      " authentic layout directive(s)";
        recordTrace(cur, cur, "seed_layouts", {}, true, lastStatus_);
        return TransitionResult::success();
    }

    // Removes all `layout` directives matching <mode> from sandbox config.cfg.
    TransitionResult removeLayoutsForMode(std::string_view mode) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedMode = trimAscii(mode);
        if (trimmedMode.empty()) {
            return failAndTrace(cur, cur, "remove_layouts_for_mode", trimmedMode,
                                "layout mode must not be empty");
        }
        profile::GameConfig cfg;
        std::size_t removed = 0;
        try {
            cfg = store_.loadConfig();
            removed = cfg.removeLayoutsForMode(trimmedMode);
            if (removed == 0) {
                return failAndTrace(cur, cur, "remove_layouts_for_mode", trimmedMode,
                                    "no layouts found for mode: " +
                                        std::string(trimmedMode));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "remove_layouts_for_mode", trimmedMode,
                                ex.what());
        }
        lastStatus_ = "Removed " + std::to_string(removed) +
                      " layout directive(s) for mode " + std::string(trimmedMode);
        recordTrace(cur, cur, "remove_layouts_for_mode", trimmedMode, true,
                    lastStatus_);
        return TransitionResult::success();
    }

    // Removes all `layout` directives referencing <screenRef> from sandbox config.cfg.
    TransitionResult removeLayoutsForScreenRef(std::string_view screenRef) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedScreenRef = trimAscii(screenRef);
        if (trimmedScreenRef.empty()) {
            return failAndTrace(cur, cur, "remove_layouts_for_screen", trimmedScreenRef,
                                "layout screenRef must not be empty");
        }
        profile::GameConfig cfg;
        std::size_t removed = 0;
        try {
            cfg = store_.loadConfig();
            removed = cfg.removeLayoutsForScreenRef(trimmedScreenRef);
            if (removed == 0) {
                return failAndTrace(cur, cur, "remove_layouts_for_screen",
                                    trimmedScreenRef,
                                    "no layouts found for screenRef: " +
                                        std::string(trimmedScreenRef));
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "remove_layouts_for_screen",
                                trimmedScreenRef, ex.what());
        }
        lastStatus_ = "Removed " + std::to_string(removed) +
                      " layout directive(s) for " + std::string(trimmedScreenRef);
        recordTrace(cur, cur, "remove_layouts_for_screen", trimmedScreenRef, true,
                    lastStatus_);
        return TransitionResult::success();
    }

    // Toggles a verified boolean config.cfg cvar and persists it inside the sandbox.
    TransitionResult toggleSetting(std::string_view cvarKey) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedKey = trimAscii(cvarKey);
        if (trimmedKey.empty()) {
            return failAndTrace(cur, cur, "toggle_setting", trimmedKey,
                                "setting key must not be empty");
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "toggle_setting", trimmedKey, ex.what());
        }
        SettingsSnapshot s = profile::toSettingsSnapshot(cfg);
        bool newValue = false;
        if (trimmedKey == "cl_hud") {
            s.hudEnabled = !s.hudEnabled;
            newValue = s.hudEnabled;
        } else if (trimmedKey == "cl_ammostring") {
            s.ammoStringEnabled = !s.ammoStringEnabled;
            newValue = s.ammoStringEnabled;
        } else if (trimmedKey == "cl_showwind") {
            s.showWindEnabled = !s.showWindEnabled;
            newValue = s.showWindEnabled;
        } else if (trimmedKey == "game_autoreload") {
            s.autoReloadEnabled = !s.autoReloadEnabled;
            newValue = s.autoReloadEnabled;
        } else if (trimmedKey == "interfacemusic") {
            s.interfaceMusicEnabled = !s.interfaceMusicEnabled;
            newValue = s.interfaceMusicEnabled;
        } else if (trimmedKey == "quickexitmenu") {
            s.quickExitMenuEnabled = !s.quickExitMenuEnabled;
            newValue = s.quickExitMenuEnabled;
        } else if (trimmedKey == "snd_3denabled") {
            s.sound3DEnabled = !s.sound3DEnabled;
            newValue = s.sound3DEnabled;
        } else if (trimmedKey == "snd_music") {
            s.soundMusicEnabled = !s.soundMusicEnabled;
            newValue = s.soundMusicEnabled;
        } else if (trimmedKey == "ambient_animals") {
            s.ambientAnimalsEnabled = !s.ambientAnimalsEnabled;
            newValue = s.ambientAnimalsEnabled;
        } else if (trimmedKey == "gfx_fastscopes") {
            s.fastScopesEnabled = !s.fastScopesEnabled;
            newValue = s.fastScopesEnabled;
        } else if (trimmedKey == "snd_3dsoftware") {
            s.sound3DSoftware = !s.sound3DSoftware;
            newValue = s.sound3DSoftware;
        } else if (trimmedKey == "inp_aiming_nload") {
            s.inputAimingNoLoad = !s.inputAimingNoLoad;
            newValue = s.inputAimingNoLoad;
        } else if (trimmedKey == "inp_slope") {
            s.inputSlopeEnabled = !s.inputSlopeEnabled;
            newValue = s.inputSlopeEnabled;
        } else if (trimmedKey == "cl_lgunimage") {
            s.leftGunImage = !s.leftGunImage;
            newValue = s.leftGunImage;
        } else if (trimmedKey == "game_projectiles") {
            s.gameProjectilesEnabled = !s.gameProjectilesEnabled;
            newValue = s.gameProjectilesEnabled;
        } else {
            return failAndTrace(cur, cur, "toggle_setting", trimmedKey,
                                "unknown or non-boolean setting: " + std::string(trimmedKey));
        }
        try {
            profile::applySettingsSnapshot(cfg, s);
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "toggle_setting", trimmedKey, ex.what());
        }
        lastStatus_ = "Toggled " + std::string(trimmedKey) + " to " + (newValue ? "On" : "Off");
        recordTrace(cur, cur, "toggle_setting", trimmedKey, true, lastStatus_);
        return TransitionResult::success();
    }

    // Sets a verified integer config.cfg cvar and persists it inside the sandbox.
    TransitionResult setSettingInt(std::string_view cvarKey, std::int32_t value) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedKey = trimAscii(cvarKey);
        if (trimmedKey.empty()) {
            return failAndTrace(cur, cur, "set_setting_int", trimmedKey,
                                "setting key must not be empty");
        }
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "set_setting_int", trimmedKey, ex.what());
        }
        SettingsSnapshot s = profile::toSettingsSnapshot(cfg);
        if (trimmedKey == "cl_huddepth") {
            s.hudDepth = value;
        } else if (trimmedKey == "cl_scopeindex") {
            s.scopeIndex = value;
        } else if (trimmedKey == "cl_fov") {
            s.fov = value;
        } else if (trimmedKey == "snd_3dresolution") {
            s.sound3DResolution = value;
        } else if (trimmedKey == "cfg_sysprofile") {
            s.systemProfile = value;
        } else {
            return failAndTrace(cur, cur, "set_setting_int", trimmedKey,
                                "unknown or non-integer setting: " + std::string(trimmedKey));
        }
        try {
            profile::applySettingsSnapshot(cfg, s);
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "set_setting_int", trimmedKey, ex.what());
        }
        lastStatus_ = "Set " + std::string(trimmedKey) + " to " + std::to_string(value);
        recordTrace(cur, cur, "set_setting_int", trimmedKey, true, lastStatus_);
        return TransitionResult::success();
    }

    // Resets SettingsSnapshot cvars in sandbox config.cfg back to defaults,
    // optionally preserving last_hunter and last_mission.
    TransitionResult resetSettingsToDefaults(bool preserveLastRefs = true) {
        const ScreenId cur = flow_.currentScreen();
        profile::GameConfig cfg;
        try {
            cfg = store_.loadConfig();
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "reset_settings", {}, ex.what());
        }
        SettingsSnapshot defaults;
        if (preserveLastRefs) {
            defaults.lastHunter = cfg.lastHunter();
            defaults.lastMission = cfg.lastMission();
        }
        try {
            profile::applySettingsSnapshot(cfg, defaults);
            if (!preserveLastRefs) {
                cfg.setLastHunter({});
                cfg.setLastMission({});
            }
            store_.saveConfig(cfg);
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "reset_settings", {}, ex.what());
        }
        lastStatus_ = preserveLastRefs ? "Reset settings to defaults (kept hunter/mission)"
                                       : "Reset settings to defaults";
        recordTrace(cur, cur, "reset_settings", {}, true, lastStatus_);
        return TransitionResult::success();
    }

    void saveSettings(const SettingsSnapshot& settings) {
        try {
            profile::GameConfig cfg = store_.loadConfig();
            profile::applySettingsSnapshot(cfg, settings);
            store_.saveConfig(cfg);
            lastStatus_ = "Saved settings";
            recordTrace(flow_.currentScreen(), flow_.currentScreen(), "save_settings",
                        settings.lastHunter, true, lastStatus_);
        } catch (const std::exception& ex) {
            lastStatus_ = ex.what();
            recordTrace(flow_.currentScreen(), flow_.currentScreen(), "save_settings",
                        settings.lastHunter, false, lastStatus_);
        }
    }

    // Dispatch a ScreenAction id emitted by the current ScreenViewModel.
    TransitionResult dispatchAction(std::string_view actionId,
                                    std::string_view payload = {}) {
        const ScreenId cur = flow_.currentScreen();
        const std::string_view trimmedPayload = trimAscii(payload);
        const auto finish = [&](TransitionResult res) -> TransitionResult {
            if (!res.ok) {
                lastStatus_ = res.error;
            }
            recordTrace(cur, flow_.currentScreen(), actionId, trimmedPayload, res.ok,
                        res.ok ? lastStatus_ : res.error);
            return res;
        };

        if (cur == ScreenId::MainMenu) {
            if (actionId == "toggle_setting") {
                return toggleSetting(payload);
            }
            if (actionId == "remove_setting") {
                return removeSetting(payload);
            }
            if (actionId == "set_setting") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(cur, cur, actionId, trimmedPayload,
                                        "expected '<key>=<value>' payload for set_setting");
                }
                const std::string_view key = trimAscii(payload.substr(0, eq));
                const std::string_view val = payload.substr(eq + 1);
                if (key.empty()) {
                    return failAndTrace(cur, cur, actionId, trimmedPayload,
                                        "setting key must not be empty");
                }
                return setSetting(key, val);
            }
            if (actionId == "copy_setting") {
                const std::size_t sep = payload.find("->");
                if (sep == std::string_view::npos) {
                    return failAndTrace(cur, cur, actionId, trimmedPayload,
                                        "expected '<srcKey>-><dstKey>' payload for copy_setting");
                }
                return copySetting(trimAscii(payload.substr(0, sep)),
                                   trimAscii(payload.substr(sep + 2)));
            }
            if (actionId == "clear_settings") {
                return clearSettings();
            }
            if (actionId == "remove_settings_prefix") {
                return removeSettingsWithPrefix(payload);
            }
            if (actionId == "rename_setting") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(cur, cur, actionId, trimmedPayload,
                                        "expected '<oldKey>=<newKey>' payload for rename_setting");
                }
                const std::string_view oldKey = trimAscii(payload.substr(0, eq));
                const std::string_view newKey = trimAscii(payload.substr(eq + 1));
                if (oldKey.empty() || newKey.empty()) {
                    return failAndTrace(cur, cur, actionId, trimmedPayload,
                                        "expected '<oldKey>=<newKey>' payload for rename_setting");
                }
                return renameSetting(oldKey, newKey);
            }
            if (actionId == "swap_settings") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(cur, cur, actionId, trimmedPayload,
                                        "expected '<keyA>=<keyB>' payload for swap_settings");
                }
                const std::string_view keyA = trimAscii(payload.substr(0, eq));
                const std::string_view keyB = trimAscii(payload.substr(eq + 1));
                if (keyA.empty() || keyB.empty()) {
                    return failAndTrace(cur, cur, actionId, trimmedPayload,
                                        "expected '<keyA>=<keyB>' payload for swap_settings");
                }
                return swapSettings(keyA, keyB);
            }
            if (actionId == "toggle_setting_bool") {
                return toggleSettingBool(payload);
            }
            if (actionId == "replace_setting_value") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<oldValue>=<newValue>' payload for replace_setting_value");
                }
                return replaceSettingValue(payload.substr(0, eq), payload.substr(eq + 1));
            }
            if (actionId == "reset_setting") {
                return resetSingleSetting(payload);
            }
            if (actionId == "set_setting_int") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(cur, cur, actionId, trimmedPayload,
                                        "expected '<key>=<int>' payload for set_setting_int");
                }
                const std::string_view key = trimAscii(payload.substr(0, eq));
                const std::string_view valStr = trimAscii(payload.substr(eq + 1));
                if (key.empty() || valStr.empty()) {
                    return failAndTrace(cur, cur, actionId, trimmedPayload,
                                        "expected '<key>=<int>' payload for set_setting_int");
                }
                std::int32_t parsed = 0;
                const auto [ptr, ec] =
                    std::from_chars(valStr.data(), valStr.data() + valStr.size(), parsed);
                if (ec != std::errc{} || ptr != valStr.data() + valStr.size()) {
                    return failAndTrace(cur, cur, actionId, trimmedPayload,
                                        "invalid integer value for setting: " +
                                            std::string(valStr));
                }
                return setSettingInt(key, parsed);
            }
            if (actionId == "reset_settings") {
                const std::string_view mode = trimAscii(payload);
                if (mode.empty() || mode == "keep_refs") {
                    return resetSettingsToDefaults(true);
                }
                if (mode == "clear_refs") {
                    return resetSettingsToDefaults(false);
                }
                return failAndTrace(cur, cur, actionId, mode,
                                    "unknown reset_settings mode: " + std::string(mode));
            }
            if (actionId == "set_bind") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<key>=<cmd>[|<cmd2>]' payload for set_bind");
                }
                const std::string_view key = trimAscii(payload.substr(0, eq));
                const std::string_view rest = trimAscii(payload.substr(eq + 1));
                if (key.empty() || rest.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<key>=<cmd>[|<cmd2>]' payload for set_bind");
                }
                const std::size_t pipe = rest.find('|');
                const std::string_view primary =
                    trimAscii(pipe == std::string_view::npos ? rest : rest.substr(0, pipe));
                const std::string_view secondary =
                    trimAscii(pipe == std::string_view::npos ? std::string_view{} : rest.substr(pipe + 1));
                return setControlBind(key, primary, secondary);
            }
            if (actionId == "remove_bind") {
                return removeControlBind(payload);
            }
            if (actionId == "clear_secondary_bind") {
                return clearSecondaryControlBind(payload);
            }
            if (actionId == "set_secondary_bind") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<key>=<cmd2>' payload for set_secondary_bind");
                }
                const std::string_view key = trimAscii(payload.substr(0, eq));
                const std::string_view cmd2 = trimAscii(payload.substr(eq + 1));
                if (key.empty() || cmd2.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<key>=<cmd2>' payload for set_secondary_bind");
                }
                return setSecondaryControlBind(key, cmd2);
            }
            if (actionId == "promote_secondary_bind") {
                return promoteSecondaryControlBind(payload);
            }
            if (actionId == "clear_binds") {
                return clearControlBinds();
            }
            if (actionId == "unbind_command") {
                return unbindControlCommand(payload);
            }
            if (actionId == "replace_bind_command") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<oldCmd>=<newCmd>' payload for replace_bind_command");
                }
                const std::string_view oldCmd = trimAscii(payload.substr(0, eq));
                const std::string_view newCmd = trimAscii(payload.substr(eq + 1));
                if (oldCmd.empty() || newCmd.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<oldCmd>=<newCmd>' payload for replace_bind_command");
                }
                return replaceControlCommand(oldCmd, newCmd);
            }
            if (actionId == "copy_bind") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<srcKey>=<dstKey>' payload for copy_bind");
                }
                const std::string_view srcKey = trimAscii(payload.substr(0, eq));
                const std::string_view dstKey = trimAscii(payload.substr(eq + 1));
                if (srcKey.empty() || dstKey.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<srcKey>=<dstKey>' payload for copy_bind");
                }
                return copyControlBind(srcKey, dstKey);
            }
            if (actionId == "remap_bind") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<oldKey>=<newKey>' payload for remap_bind");
                }
                const std::string_view oldKey = trimAscii(payload.substr(0, eq));
                const std::string_view newKey = trimAscii(payload.substr(eq + 1));
                if (oldKey.empty() || newKey.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<oldKey>=<newKey>' payload for remap_bind");
                }
                return remapControlBind(oldKey, newKey);
            }
            if (actionId == "swap_binds") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<keyA>=<keyB>' payload for swap_binds");
                }
                const std::string_view keyA = trimAscii(payload.substr(0, eq));
                const std::string_view keyB = trimAscii(payload.substr(eq + 1));
                if (keyA.empty() || keyB.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<keyA>=<keyB>' payload for swap_binds");
                }
                return swapControlBinds(keyA, keyB);
            }
            if (actionId == "set_layout") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<target>=<mode>|<screenRef>' payload for set_layout");
                }
                const std::string_view target = trimAscii(payload.substr(0, eq));
                const std::string_view rest = payload.substr(eq + 1);
                const std::size_t pipe = rest.find('|');
                if (pipe == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<target>=<mode>|<screenRef>' payload for set_layout");
                }
                const std::string_view mode = trimAscii(rest.substr(0, pipe));
                const std::string_view screenRef = trimAscii(rest.substr(pipe + 1));
                if (target.empty() || mode.empty() || screenRef.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<target>=<mode>|<screenRef>' payload for set_layout");
                }
                return setLayoutDirective(mode, target, screenRef);
            }
            if (actionId == "remove_layout") {
                return removeLayoutDirective(payload);
            }
            if (actionId == "set_layout_mode") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<target>=<mode>' payload for set_layout_mode");
                }
                const std::string_view target = trimAscii(payload.substr(0, eq));
                const std::string_view newMode = trimAscii(payload.substr(eq + 1));
                if (target.empty() || newMode.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<target>=<mode>' payload for set_layout_mode");
                }
                return setLayoutMode(target, newMode);
            }
            if (actionId == "set_layout_screen") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<target>=<screenRef>' payload for set_layout_screen");
                }
                const std::string_view target = trimAscii(payload.substr(0, eq));
                const std::string_view newScreenRef = trimAscii(payload.substr(eq + 1));
                if (target.empty() || newScreenRef.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<target>=<screenRef>' payload for set_layout_screen");
                }
                return setLayoutScreenRef(target, newScreenRef);
            }
            if (actionId == "copy_layout") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<sourceTarget>=<destTarget>' payload for copy_layout");
                }
                const std::string_view src = trimAscii(payload.substr(0, eq));
                const std::string_view dst = trimAscii(payload.substr(eq + 1));
                if (src.empty() || dst.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<sourceTarget>=<destTarget>' payload for copy_layout");
                }
                return copyLayoutDirective(src, dst);
            }
            if (actionId == "remap_layout") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<oldTarget>=<newTarget>' payload for remap_layout");
                }
                const std::string_view oldTarget = trimAscii(payload.substr(0, eq));
                const std::string_view newTarget = trimAscii(payload.substr(eq + 1));
                if (oldTarget.empty() || newTarget.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<oldTarget>=<newTarget>' payload for remap_layout");
                }
                return remapLayoutTarget(oldTarget, newTarget);
            }
            if (actionId == "swap_layouts") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<targetA>=<targetB>' payload for swap_layouts");
                }
                const std::string_view targetA = trimAscii(payload.substr(0, eq));
                const std::string_view targetB = trimAscii(payload.substr(eq + 1));
                if (targetA.empty() || targetB.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<targetA>=<targetB>' payload for swap_layouts");
                }
                return swapLayoutTargets(targetA, targetB);
            }
            if (actionId == "replace_layout_screen") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<oldScreenRef>=<newScreenRef>' payload for replace_layout_screen");
                }
                const std::string_view oldRef = trimAscii(payload.substr(0, eq));
                const std::string_view newRef = trimAscii(payload.substr(eq + 1));
                if (oldRef.empty() || newRef.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<oldScreenRef>=<newScreenRef>' payload for replace_layout_screen");
                }
                return replaceLayoutScreenRef(oldRef, newRef);
            }
            if (actionId == "replace_layout_mode") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<oldMode>=<newMode>' payload for replace_layout_mode");
                }
                const std::string_view oldMode = trimAscii(payload.substr(0, eq));
                const std::string_view newMode = trimAscii(payload.substr(eq + 1));
                if (oldMode.empty() || newMode.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<oldMode>=<newMode>' payload for replace_layout_mode");
                }
                return replaceLayoutMode(oldMode, newMode);
            }
            if (actionId == "toggle_layout_mode") {
                return toggleLayoutMode(payload);
            }
            if (actionId == "restore_layout") {
                return restoreAuthenticLayout(payload);
            }
            if (actionId == "seed_layouts") {
                return seedAuthenticLayouts();
            }
            if (actionId == "remove_layouts_for_mode") {
                return removeLayoutsForMode(payload);
            }
            if (actionId == "remove_layouts_for_screen") {
                return removeLayoutsForScreenRef(payload);
            }
            if (actionId == "clear_layouts") {
                return clearLayoutDirectives();
            }
            if (actionId == "backup_config") {
                return backupConfig(payload);
            }
            if (actionId == "restore_config") {
                return restoreConfig(payload);
            }
            if (actionId == "delete_config_backup") {
                return deleteConfigBackup(payload);
            }
            if (actionId == "copy_config_backup") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<sourceName>=<destName>' payload for copy_config_backup");
                }
                const std::string_view srcName = trimAscii(payload.substr(0, eq));
                const std::string_view dstName = trimAscii(payload.substr(eq + 1));
                if (srcName.empty() || dstName.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<sourceName>=<destName>' payload for copy_config_backup");
                }
                return copyConfigBackup(srcName, dstName);
            }
            if (actionId == "rename_config_backup") {
                const std::size_t eq = payload.find('=');
                if (eq == std::string_view::npos) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<oldName>=<newName>' payload for rename_config_backup");
                }
                const std::string_view oldName = trimAscii(payload.substr(0, eq));
                const std::string_view newName = trimAscii(payload.substr(eq + 1));
                if (oldName.empty() || newName.empty()) {
                    return failAndTrace(
                        cur, cur, actionId, trimmedPayload,
                        "expected '<oldName>=<newName>' payload for rename_config_backup");
                }
                return renameConfigBackup(oldName, newName);
            }
            if (actionId == "merge_config_backup") {
                const std::size_t pipe = payload.find('|');
                const std::string_view name =
                    trimAscii(pipe == std::string_view::npos ? payload : payload.substr(0, pipe));
                const std::string_view mode =
                    trimAscii(pipe == std::string_view::npos ? std::string_view{} : payload.substr(pipe + 1));
                if (name.empty()) {
                    return failAndTrace(cur, cur, actionId, name,
                                        "backup name must not be empty");
                }
                if (!mode.empty() && mode != "overwrite" && mode != "keep") {
                    return failAndTrace(cur, cur, actionId, mode,
                                        "unknown merge_config_backup mode: " + std::string(mode));
                }
                const bool overwriteExisting = (mode != "keep");
                return mergeConfigFromBackup(name, overwriteExisting);
            }
            if (actionId == "clear_config_backups") {
                return clearConfigBackups();
            }
        }
        if (actionId == "create" && cur == ScreenId::ProfileSelect) {
            return createHunter(payload, true);
        }
        if (actionId == "select_profile" && cur == ScreenId::ProfileSelect) {
            return selectHunter(payload);
        }
        if (actionId == "load_last_hunter" && cur == ScreenId::ProfileSelect) {
            return loadLastHunterImpl(true);
        }
        if (actionId == "copy_hunter" && cur == ScreenId::ProfileSelect) {
            const std::size_t eq = payload.find('=');
            if (eq == std::string_view::npos) {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<sourceName>=<destName>' payload for copy_hunter");
            }
            const std::string_view srcName = trimAscii(payload.substr(0u, eq));
            const std::string_view dstName = trimAscii(payload.substr(eq + 1u));
            if (srcName.empty() || dstName.empty()) {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<sourceName>=<destName>' payload for copy_hunter");
            }
            return copyHunter(srcName, dstName);
        }
        if (actionId == "rename_hunter" && cur == ScreenId::ProfileSelect) {
            const std::size_t eq = payload.find('=');
            if (eq == std::string_view::npos) {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<oldName>=<newName>' payload for rename_hunter");
            }
            const std::string_view oldName = trimAscii(payload.substr(0u, eq));
            const std::string_view newName = trimAscii(payload.substr(eq + 1u));
            if (oldName.empty() || newName.empty()) {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<oldName>=<newName>' payload for rename_hunter");
            }
            return renameHunter(oldName, newName);
        }
        if (actionId == "save_episode_marker" && cur == ScreenId::ProfileSelect) {
            const std::size_t colon = payload.find(':');
            if (colon == std::string_view::npos) {
                return failAndTrace(
                    cur, cur, actionId, trimmedPayload,
                    "expected '<hunterName>:<d1><d2>[=<token>]' payload for save_episode_marker");
            }
            const std::string_view name = trimAscii(payload.substr(0u, colon));
            const std::string_view rest = payload.substr(colon + 1u);
            const std::size_t eq = rest.find('=');
            const std::string_view digits =
                trimAscii(eq == std::string_view::npos ? rest : rest.substr(0u, eq));
            const std::string_view token =
                trimAscii(eq == std::string_view::npos ? std::string_view("ABCDE") : rest.substr(eq + 1u));
            if (name.empty() || digits.size() != 2u ||
                digits[0] < '0' || digits[0] > '9' ||
                digits[1] < '0' || digits[1] > '9' ||
                token.empty()) {
                return failAndTrace(
                    cur, cur, actionId, trimmedPayload,
                    "expected '<hunterName>:<d1><d2>[=<token>]' payload for save_episode_marker");
            }
            return saveHunterEpisodeMarker(name, digits[0] - '0', digits[1] - '0', token);
        }
        if (actionId == "delete_episode_marker" && cur == ScreenId::ProfileSelect) {
            const std::size_t colon = payload.find(':');
            if (colon == std::string_view::npos) {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<hunterName>:<d1><d2>' payload for delete_episode_marker");
            }
            const std::string_view name = trimAscii(payload.substr(0u, colon));
            const std::string_view digits = trimAscii(payload.substr(colon + 1u));
            if (name.empty() || digits.size() != 2u ||
                digits[0] < '0' || digits[0] > '9' ||
                digits[1] < '0' || digits[1] > '9') {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<hunterName>:<d1><d2>' payload for delete_episode_marker");
            }
            return deleteHunterEpisodeMarker(name, digits[0] - '0', digits[1] - '0');
        }
        if (actionId == "clear_episode_markers" && cur == ScreenId::ProfileSelect) {
            return clearHunterEpisodeMarkers(payload);
        }
        if (actionId == "backup_hunter" && cur == ScreenId::ProfileSelect) {
            const std::size_t eq = payload.find('=');
            if (eq == std::string_view::npos) {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<hunterName>=<snapshotName>' payload for backup_hunter");
            }
            const std::string_view hunterName = trimAscii(payload.substr(0u, eq));
            const std::string_view snapshotName = trimAscii(payload.substr(eq + 1u));
            if (hunterName.empty() || snapshotName.empty()) {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<hunterName>=<snapshotName>' payload for backup_hunter");
            }
            return backupHunter(hunterName, snapshotName);
        }
        if (actionId == "restore_hunter_backup" && cur == ScreenId::ProfileSelect) {
            const std::size_t eq = payload.find('=');
            if (eq == std::string_view::npos) {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<snapshotName>=<targetHunterName>' payload for restore_hunter_backup");
            }
            const std::string_view snapshotName = trimAscii(payload.substr(0u, eq));
            const std::string_view targetHunterName = trimAscii(payload.substr(eq + 1u));
            if (snapshotName.empty() || targetHunterName.empty()) {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<snapshotName>=<targetHunterName>' payload for restore_hunter_backup");
            }
            return restoreHunterBackup(snapshotName, targetHunterName);
        }
        if (actionId == "delete_hunter_backup" && cur == ScreenId::ProfileSelect) {
            return deleteHunterBackup(payload);
        }
        if (actionId == "copy_hunter_backup" && cur == ScreenId::ProfileSelect) {
            const std::size_t eq = payload.find('=');
            if (eq == std::string_view::npos) {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<sourceName>=<destName>' payload for copy_hunter_backup");
            }
            const std::string_view sourceName = trimAscii(payload.substr(0u, eq));
            const std::string_view destName = trimAscii(payload.substr(eq + 1u));
            if (sourceName.empty() || destName.empty()) {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<sourceName>=<destName>' payload for copy_hunter_backup");
            }
            return copyHunterBackup(sourceName, destName);
        }
        if (actionId == "rename_hunter_backup" && cur == ScreenId::ProfileSelect) {
            const std::size_t eq = payload.find('=');
            if (eq == std::string_view::npos) {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<oldName>=<newName>' payload for rename_hunter_backup");
            }
            const std::string_view oldName = trimAscii(payload.substr(0u, eq));
            const std::string_view newName = trimAscii(payload.substr(eq + 1u));
            if (oldName.empty() || newName.empty()) {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<oldName>=<newName>' payload for rename_hunter_backup");
            }
            return renameHunterBackup(oldName, newName);
        }
        if (actionId == "clear_hunter_backups" && cur == ScreenId::ProfileSelect) {
            return clearHunterBackups();
        }
        if (actionId == "save_active_hunter" && cur == ScreenId::ProfileSelect) {
            return saveActiveHunter();
        }
        if (actionId == "reload_active_hunter" && cur == ScreenId::ProfileSelect) {
            return reloadActiveHunter();
        }
        if (actionId == "backup_active_hunter" && cur == ScreenId::ProfileSelect) {
            return backupActiveHunter(payload);
        }
        if (actionId == "restore_active_hunter_backup" && cur == ScreenId::ProfileSelect) {
            return restoreActiveHunterBackup(payload);
        }
        if (actionId == "copy_active_hunter" && cur == ScreenId::ProfileSelect) {
            return copyActiveHunter(payload);
        }
        if (actionId == "rename_active_hunter" && cur == ScreenId::ProfileSelect) {
            return renameActiveHunter(payload);
        }
        if (actionId == "delete_active_hunter" && cur == ScreenId::ProfileSelect) {
            return requestDeleteActiveHunter();
        }
        if (actionId == "save_active_episode_marker" && cur == ScreenId::ProfileSelect) {
            const std::size_t eq = payload.find('=');
            const std::string_view digits =
                trimAscii(eq == std::string_view::npos ? payload : payload.substr(0u, eq));
            const std::string_view token =
                trimAscii(eq == std::string_view::npos ? std::string_view("ABCDE") : payload.substr(eq + 1u));
            if (digits.size() != 2u ||
                digits[0] < '0' || digits[0] > '9' ||
                digits[1] < '0' || digits[1] > '9' ||
                token.empty()) {
                return failAndTrace(
                    cur, cur, actionId, trimmedPayload,
                    "expected '<d1><d2>[=<token>]' payload for save_active_episode_marker");
            }
            return saveActiveHunterEpisodeMarker(digits[0] - '0', digits[1] - '0', token);
        }
        if (actionId == "delete_active_episode_marker" && cur == ScreenId::ProfileSelect) {
            const std::string_view digits = trimAscii(payload);
            if (digits.size() != 2u ||
                digits[0] < '0' || digits[0] > '9' ||
                digits[1] < '0' || digits[1] > '9') {
                return failAndTrace(cur, cur, actionId, trimmedPayload,
                                    "expected '<d1><d2>' payload for delete_active_episode_marker");
            }
            return deleteActiveHunterEpisodeMarker(digits[0] - '0', digits[1] - '0');
        }
        if (actionId == "clear_active_episode_markers" && cur == ScreenId::ProfileSelect) {
            return clearActiveHunterEpisodeMarkers();
        }
        if (actionId == "delete" && cur == ScreenId::ProfileSelect) {
            return requestDeleteHunter(payload);
        }
        if (actionId == "confirm_delete") {
            return confirmDeleteHunter();
        }
        if (actionId == "cancel_delete") {
            cancelDeleteHunter();
            return TransitionResult::success();
        }
        if (cur == ScreenId::ContractSelect) {
            if (actionId == "select_contract") {
                return selectContract(payload);
            }
            if (actionId == "save_last_mission") {
                return saveLastMission(payload);
            }
            if (actionId == "select_last_mission") {
                return selectLastMission();
            }
        }
        if (cur == ScreenId::LoadoutStore) {
            if (actionId == "buy_weapon") {
                return purchaseItemAndSave(StoreItem::Kind::Weapon, payload);
            }
            if (actionId == "buy_equipment") {
                return purchaseItemAndSave(StoreItem::Kind::Equipment, payload);
            }
            if (actionId == "equip_weapon") {
                return equipWeaponAndSave(payload);
            }
            if (actionId == "equip_weapon_slot") {
                return equipWeaponSlotAndSave(payload, true);
            }
            if (actionId == "unequip_weapon_slot") {
                return equipWeaponSlotAndSave(payload, false);
            }
            if (actionId == "equip_equipment") {
                return equipEquipmentAndSave(payload, true);
            }
            if (actionId == "unequip_equipment") {
                return equipEquipmentAndSave(payload, false);
            }
        }
        if (actionId == "briefing" && (cur == ScreenId::ContractSelect || cur == ScreenId::LoadoutStore)) {
            return finish(flow_.enterHuntBriefing());
        }
        if (actionId == "launch" && cur == ScreenId::HuntBriefing) {
            return finish(flow_.transitionTo(ScreenId::Loading));
        }
        if (cur == ScreenId::TrophyRoom) {
            if (actionId == "sort_slot") {
                trophySortOrder_ = TrophySortOrder::SlotIndex;
                lastStatus_ = "Sorted trophies by Slot";
                return finish(TransitionResult::success());
            }
            if (actionId == "sort_weight") {
                trophySortOrder_ = TrophySortOrder::WeightDescending;
                lastStatus_ = "Sorted trophies by Weight";
                return finish(TransitionResult::success());
            }
            if (actionId == "sort_species") {
                trophySortOrder_ = TrophySortOrder::SpeciesAscending;
                lastStatus_ = "Sorted trophies by Species";
                return finish(TransitionResult::success());
            }
            if (actionId == "cycle_sort") {
                trophySortOrder_ = nextSortOrder(trophySortOrder_);
                lastStatus_ = "Sorted trophies by " + std::string(sortOrderName(trophySortOrder_));
                return finish(TransitionResult::success());
            }
            if (actionId == "filter_species") {
                const std::string_view trimmed = trimAscii(payload);
                if (trimmed.empty()) {
                    trophySpeciesFilter_.clear();
                    lastStatus_ = "Cleared trophy species filter";
                } else {
                    trophySpeciesFilter_.assign(trimmed);
                    lastStatus_ = "Filtered trophies to " + trophySpeciesFilter_;
                }
                recordTrace(cur, cur, actionId, trophySpeciesFilter_, true, lastStatus_);
                return TransitionResult::success();
            }
            if (actionId == "clear_filter") {
                trophySpeciesFilter_.clear();
                lastStatus_ = "Cleared trophy species filter";
                return finish(TransitionResult::success());
            }
            if (actionId == "inspect_trophy") {
                const std::string_view trimmed = trimAscii(payload);
                if (trimmed.empty()) {
                    return failAndTrace(cur, cur, actionId, trimmed,
                                        "trophy actor name must not be empty");
                }
                const auto card = inspectTrophyActor(trimmed);
                if (!card.has_value()) {
                    return failAndTrace(cur, cur, actionId, trimmed,
                                        "trophy actor not found: " + std::string(trimmed));
                }
                lastStatus_ = "Inspected trophy: " + card->title;
                recordTrace(cur, cur, actionId, card->actorName, true, lastStatus_);
                return TransitionResult::success();
            }
        }
        if (cur == ScreenId::Dinopedia) {
            if (actionId == "filter_carnivore") {
                dinopediaDietFilter_ = true;
                lastStatus_ = "Filtered Dinopedia to Carnivores";
                return finish(TransitionResult::success());
            }
            if (actionId == "filter_herbivore") {
                dinopediaDietFilter_ = false;
                lastStatus_ = "Filtered Dinopedia to Herbivores";
                return finish(TransitionResult::success());
            }
            if (actionId == "clear_diet_filter") {
                dinopediaDietFilter_.reset();
                lastStatus_ = "Cleared Dinopedia diet filter";
                return finish(TransitionResult::success());
            }
            if (actionId == "inspect_species") {
                const std::string_view trimmed = trimAscii(payload);
                if (trimmed.empty()) {
                    return failAndTrace(cur, cur, actionId, trimmed,
                                        "species name must not be empty");
                }
                if (!dinopedia_) {
                    return failAndTrace(cur, cur, actionId, trimmed,
                                        "dinopedia catalog not available");
                }
                const DinopediaCard* card = inspectDinopediaSpecies(trimmed);
                if (!card) {
                    return failAndTrace(cur, cur, actionId, trimmed,
                                        "species not found: " + std::string(trimmed));
                }
                lastStatus_ = "Inspected species: " + card->speciesName;
                recordTrace(cur, cur, actionId, card->speciesName, true, lastStatus_);
                return TransitionResult::success();
            }
        }

        // Standard navigation actions looked up from the current view-model.
        const ScreenViewModel vm = buildCurrentView();
        const ScreenAction* action = vm.findAction(actionId);
        if (!action) {
            return finish(TransitionResult::fail("unknown action '" + std::string(actionId) +
                                                 "' on screen " + std::string(screenName(cur))));
        }
        if (!action->enabled) {
            return finish(TransitionResult::fail(action->disabledReason.empty()
                                                     ? "action disabled: " + std::string(actionId)
                                                     : action->disabledReason));
        }
        if (action->targetScreen.has_value()) {
            return finish(flow_.transitionTo(*action->targetScreen));
        }
        return finish(TransitionResult::success());
    }

    ScreenViewModel buildCurrentView(std::optional<TrophySortOrder> trophySort = std::nullopt,
                                     std::optional<std::string_view> trophyFilter = std::nullopt) const {
        const ScreenId cur = flow_.currentScreen();
        switch (cur) {
            case ScreenId::MainMenu:
                return buildMainMenuView(flow_);
            case ScreenId::ProfileSelect: {
                const std::string active =
                    flow_.activeProfile().has_value() ? flow_.activeProfile()->name : std::string{};
                std::string last;
                try {
                    last = store_.loadConfig().lastHunter();
                } catch (const std::exception&) {
                    last.clear();
                }
                std::vector<std::string> profiles;
                try {
                    profiles = store_.listProfiles();
                } catch (const std::exception&) {
                    profiles.clear();
                }
                ScreenViewModel vm = buildProfileSelectView(profiles, active, last);
                if (pendingDeleteHunter_.has_value()) {
                    vm.summaryLines.push_back("Confirm delete: " + *pendingDeleteHunter_);
                    vm.actions.clear();
                    vm.actions.push_back({"confirm_delete", "Confirm Delete", true, std::nullopt,
                                          {}, "Permanently delete this hunter profile."});
                    vm.actions.push_back({"cancel_delete", "Cancel", true, std::nullopt, {},
                                          "Keep this hunter profile."});
                }
                return vm;
            }
            case ScreenId::ContractSelect:
                return buildContractSelectView(flow_, catalog_, enforceEpisodeGate_);
            case ScreenId::LoadoutStore:
                return buildLoadoutStoreView(flow_, catalog_, storeAssets_);
            case ScreenId::HuntBriefing:
                return buildHuntBriefingView(flow_);
            case ScreenId::Loading:
                return buildLoadingView(flow_);
            case ScreenId::InHunt:
                return buildInHuntView(flow_);
            case ScreenId::PostHuntSummary:
                return buildPostHuntSummaryView(flow_);
            case ScreenId::Credits:
                return buildCreditsView();
            case ScreenId::TrophyRoom: {
                TrophyRoomGallery gallery;
                if (flow_.activeProfile().has_value()) {
                    gallery = TrophyRoomGallery::build(flow_.activeProfile()->trophies);
                }
                const TrophySortOrder effectiveSort = trophySort.value_or(trophySortOrder_);
                const std::string_view effectiveFilter =
                    trophyFilter.value_or(std::string_view(trophySpeciesFilter_));
                return buildTrophyRoomView(gallery, effectiveSort, effectiveFilter);
            }
            case ScreenId::Dinopedia:
                if (dinopedia_) {
                    return buildDinopediaView(*dinopedia_, dinopediaDietFilter_,
                                              flow_.activeProfile().has_value());
                }
                {
                    DinopediaCatalog empty;
                    return buildDinopediaView(empty, dinopediaDietFilter_,
                                              flow_.activeProfile().has_value());
                }
            default: {
                ScreenViewModel vm;
                vm.screenId = cur;
                vm.screenKey = std::string(screenName(cur));
                vm.title = std::string(screenName(cur));
                return vm;
            }
        }
    }

private:
    ScreenViewModel buildEpisodeMarkersViewModelFor(std::string_view ownerName,
                                                    std::string_view screenKey,
                                                    std::string_view title,
                                                    std::optional<EpisodeRank> unlockedEpisode,
                                                    std::optional<std::int64_t> credits,
                                                    bool isBackup = false) const {
        const std::string_view trimmedKey = trimAscii(screenKey);
        const std::string_view trimmedTitle = trimAscii(title);
        ScreenViewModel vm;
        vm.screenId = ScreenId::ProfileSelect;
        vm.screenKey = trimmedKey.empty() ? std::string("episode_markers")
                                          : std::string(trimmedKey);
        vm.title = trimmedTitle.empty() ? std::string("Episode Markers")
                                        : std::string(trimmedTitle);
        if (credits.has_value()) {
            vm.creditsBadge = formatCreditsBadge(*credits);
        }
        vm.actions.push_back({"back", "Back", true, {}, {}});

        std::vector<std::string> markers;
        bool listFailed = false;
        std::string listError;
        try {
            markers = isBackup ? store_.listProfileBackupEpisodeMarkers(ownerName)
                               : store_.listProfileEpisodeMarkers(ownerName);
        } catch (const std::exception& ex) {
            listFailed = true;
            listError = ex.what();
        }

        const std::string_view trimmedOwner = trimAscii(ownerName);
        std::string header;
        if (!trimmedOwner.empty()) {
            header = (isBackup ? "Backup: " : "Hunter: ") + std::string(trimmedOwner);
        }
        if (unlockedEpisode.has_value()) {
            if (!header.empty()) {
                header += " | ";
            }
            header += "Unlocked: E" + std::to_string(unlockedEpisode->baseEpisode) +
                      "M" + std::to_string(unlockedEpisode->subEpisode);
        }
        if (!header.empty()) {
            header += " | ";
        }
        header += "Markers: " + std::to_string(markers.size());
        vm.summaryLines.push_back(std::move(header));

        if (listFailed) {
            vm.summaryLines.push_back("Error: " + listError);
            ScreenRow row;
            row.id = "marker_list_error";
            row.title = "Marker listing failed";
            row.subtitle = listError;
            row.badge = "Error";
            vm.rows.push_back(std::move(row));
            return vm;
        }

        if (markers.empty()) {
            vm.summaryLines.push_back("No episode markers saved.");
            return vm;
        }

        std::size_t corruptCount = 0;
        for (const auto& base : markers) {
            ScreenRow row;
            row.id = base;
            row.title = base;
            if (base.size() < 4 || base[2] < '0' || base[2] > '9' ||
                base[3] < '0' || base[3] > '9') {
                ++corruptCount;
                row.subtitle = "Invalid episode marker basename";
                row.badge = "Corrupt";
                vm.rows.push_back(std::move(row));
                continue;
            }
            const int d1 = base[2] - '0';
            const int d2 = base[3] - '0';
            try {
                const auto marker = isBackup
                                        ? store_.loadProfileBackupEpisodeMarker(ownerName, d1, d2)
                                        : store_.loadEpisodeMarker(ownerName, d1, d2);
                if (marker.has_value()) {
                    row.subtitle = "E" + std::to_string(d1) + "M" + std::to_string(d2) +
                                   " token=" + marker->token;
                    row.badge = "OK";
                } else {
                    row.subtitle = "Missing marker file";
                    row.badge = "Missing";
                }
            } catch (const std::exception& ex) {
                ++corruptCount;
                row.subtitle = ex.what();
                row.badge = "Corrupt";
            }
            vm.rows.push_back(std::move(row));
        }
        if (corruptCount > 0) {
            vm.summaryLines.push_back("Corrupt: " + std::to_string(corruptCount));
        }
        return vm;
    }

    ScreenViewModel buildTrophyRoomViewModelFor(const HunterProfileState& state,
                                                std::string_view screenKey,
                                                std::string_view title,
                                                std::string_view ownerLabel,
                                                std::string_view ownerName,
                                                TrophySortOrder sort,
                                                std::string_view speciesFilter) const {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        ScreenViewModel vm = buildTrophyRoomView(gallery, sort, speciesFilter);
        const std::string_view trimmedKey = trimAscii(screenKey);
        const std::string_view trimmedTitle = trimAscii(title);
        vm.screenKey = trimmedKey.empty() ? std::string("trophy_room")
                                          : std::string(trimmedKey);
        vm.title = trimmedTitle.empty() ? std::string("Trophy Room")
                                        : std::string(trimmedTitle);
        vm.creditsBadge = formatCreditsBadge(state.credits);
        const std::string_view trimmedOwner = trimAscii(ownerName);
        if (!trimmedOwner.empty()) {
            vm.summaryLines.insert(vm.summaryLines.begin(),
                                   std::string(ownerLabel) + std::string(trimmedOwner));
        }
        return vm;
    }

    ScreenViewModel buildTrophyPersonalBestsViewModelFor(const HunterProfileState& state,
                                                         std::string_view screenKey,
                                                         std::string_view title,
                                                         std::string_view ownerLabel,
                                                         std::string_view ownerName) const {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        const auto bests = gallery.personalBests();
        const std::string_view trimmedKey = trimAscii(screenKey);
        const std::string_view trimmedTitle = trimAscii(title);

        ScreenViewModel vm;
        vm.screenId = ScreenId::TrophyRoom;
        vm.screenKey = trimmedKey.empty() ? std::string("trophy_personal_bests")
                                          : std::string(trimmedKey);
        vm.title = trimmedTitle.empty() ? std::string("Personal Bests")
                                        : std::string(trimmedTitle);
        vm.creditsBadge = formatCreditsBadge(state.credits);
        vm.actions.push_back({"back", "Back", true, {}, {}});
        if (const std::string_view trimmedOwner = trimAscii(ownerName); !trimmedOwner.empty()) {
            vm.summaryLines.push_back(std::string(ownerLabel) + std::string(trimmedOwner));
        }
        vm.summaryLines.push_back("Personal bests: " + std::to_string(bests.size()));
        vm.summaryLines.push_back("Total trophies: " + std::to_string(gallery.totalCount()));

        vm.rows.reserve(bests.size());
        for (const TrophyRoomSign* sign : bests) {
            const std::string_view species = trimAscii(sign->trophy.species);
            const std::string_view missionLabel = trimAscii(sign->missionLabel);
            ScreenRow row;
            row.id = sign->actorName;
            row.title = species.empty() ? std::string("Unknown") : std::string(species);
            row.subtitle = sign->weightLabel + " | " + sign->sexLabel;
            if (!missionLabel.empty()) {
                row.subtitle += " | " + std::string(missionLabel);
            }
            row.value = sign->weightLabel;
            row.badge = "PB";
            row.previewAssetKey = sign->signAssetKey;
            vm.rows.push_back(std::move(row));
        }
        if (bests.empty()) {
            vm.summaryLines.push_back("No trophies recorded.");
        }
        return vm;
    }

    static std::optional<TrophyRoomInfoCard> heaviestTrophyIn(const HunterProfileState& state) {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        const TrophyRoomSign* sign = gallery.heaviest();
        if (!sign) {
            return std::nullopt;
        }
        return gallery.buildInfoCard(sign->slotIndex);
    }

    static std::optional<TrophyRoomInfoCard> lightestTrophyIn(const HunterProfileState& state) {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        const TrophyRoomSign* sign = gallery.lightest();
        if (!sign) {
            return std::nullopt;
        }
        return gallery.buildInfoCard(sign->slotIndex);
    }

    ScreenViewModel buildTrophyFilteredViewModelFor(const HunterProfileState& state,
                                                    std::string_view screenKey,
                                                    std::string_view title,
                                                    std::string_view ownerLabel,
                                                    std::string_view ownerName,
                                                    std::string_view speciesFilter,
                                                    std::string_view sexFilter,
                                                    std::int32_t minWeight,
                                                    TrophySortOrder sort) const {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        const auto matched = gallery.filteredSigns(sort, speciesFilter, sexFilter, minWeight);
        const std::string_view trimmedKey = trimAscii(screenKey);
        const std::string_view trimmedTitle = trimAscii(title);

        ScreenViewModel vm;
        vm.screenId = ScreenId::TrophyRoom;
        vm.screenKey = trimmedKey.empty() ? std::string("trophy_filtered")
                                          : std::string(trimmedKey);
        vm.title = trimmedTitle.empty() ? std::string("Filtered Trophies")
                                        : std::string(trimmedTitle);
        vm.creditsBadge = formatCreditsBadge(state.credits);
        vm.actions.push_back({"back", "Back", true, {}, {}});
        if (const std::string_view trimmedOwner = trimAscii(ownerName); !trimmedOwner.empty()) {
            vm.summaryLines.push_back(std::string(ownerLabel) + std::string(trimmedOwner));
        }
        vm.summaryLines.push_back("Sort: " + std::string(sortOrderName(sort)));

        std::string activeFilters;
        const std::string_view trimmedSpeciesFilter = trimAscii(speciesFilter);
        if (!trimmedSpeciesFilter.empty()) {
            activeFilters += "species=" + std::string(trimmedSpeciesFilter);
        }
        const std::string_view trimmedSexFilter = trimAscii(sexFilter);
        if (!trimmedSexFilter.empty()) {
            if (!activeFilters.empty()) activeFilters += ", ";
            activeFilters += "sex=" + std::string(trimmedSexFilter);
        }
        if (minWeight > 0) {
            if (!activeFilters.empty()) activeFilters += ", ";
            activeFilters += "minWeight=" + std::to_string(minWeight);
        }
        if (!activeFilters.empty()) {
            vm.summaryLines.push_back("Filters: " + activeFilters);
        }
        vm.summaryLines.push_back("Showing: " + std::to_string(matched.size()) + " of " +
                                  std::to_string(gallery.totalCount()));
        vm.summaryLines.push_back("Total trophies: " + std::to_string(gallery.totalCount()));

        vm.rows.reserve(matched.size());
        for (const TrophyRoomSign* sign : matched) {
            const std::string_view species = trimAscii(sign->trophy.species);
            const std::string_view missionLabel = trimAscii(sign->missionLabel);
            ScreenRow row;
            row.id = sign->actorName;
            row.title = species.empty() ? std::string("Unknown") : std::string(species);
            row.subtitle = sign->weightLabel + " | " + sign->sexLabel;
            if (!missionLabel.empty()) {
                row.subtitle += " | " + std::string(missionLabel);
            }
            row.value = sign->weightLabel;
            row.badge = sign->isPersonalBestForSpecies ? "PB" : "";
            row.previewAssetKey = sign->signAssetKey;
            vm.rows.push_back(std::move(row));
        }
        if (gallery.totalCount() == 0) {
            vm.summaryLines.push_back("No trophies recorded.");
        } else if (matched.empty()) {
            vm.summaryLines.push_back("No matching trophies.");
        }
        return vm;
    }

    static std::optional<TrophyRoomInfoCard> heaviestTrophyForSpeciesIn(
        const HunterProfileState& state,
        std::string_view species) {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        const TrophyRoomSign* sign = gallery.heaviestForSpecies(species);
        if (!sign) {
            return std::nullopt;
        }
        return gallery.buildInfoCard(sign->slotIndex);
    }

    static std::optional<TrophyRoomInfoCard> lightestTrophyForSpeciesIn(
        const HunterProfileState& state,
        std::string_view species) {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        const TrophyRoomSign* sign = gallery.lightestForSpecies(species);
        if (!sign) {
            return std::nullopt;
        }
        return gallery.buildInfoCard(sign->slotIndex);
    }

    ScreenViewModel buildTrophyRecentViewModelFor(const HunterProfileState& state,
                                                  std::string_view screenKey,
                                                  std::string_view title,
                                                  std::string_view ownerLabel,
                                                  std::string_view ownerName,
                                                  std::size_t maxCount) const {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        const auto& signs = gallery.signs();
        const std::size_t total = signs.size();
        const std::size_t shown = std::min(total, maxCount);
        const std::string_view trimmedKey = trimAscii(screenKey);
        const std::string_view trimmedTitle = trimAscii(title);

        ScreenViewModel vm;
        vm.screenId = ScreenId::TrophyRoom;
        vm.screenKey = trimmedKey.empty() ? std::string("trophy_recent")
                                          : std::string(trimmedKey);
        vm.title = trimmedTitle.empty() ? std::string("Recent Trophies")
                                        : std::string(trimmedTitle);
        vm.creditsBadge = formatCreditsBadge(state.credits);
        vm.actions.push_back({"back", "Back", true, {}, {}});
        if (const std::string_view trimmedOwner = trimAscii(ownerName); !trimmedOwner.empty()) {
            vm.summaryLines.push_back(std::string(ownerLabel) + std::string(trimmedOwner));
        }
        vm.summaryLines.push_back("Showing: " + std::to_string(shown) + " of " +
                                  std::to_string(total));
        vm.summaryLines.push_back("Total trophies: " + std::to_string(total));

        vm.rows.reserve(shown);
        for (std::size_t i = 0; i < shown; ++i) {
            const TrophyRoomSign& sign = signs[total - 1 - i];
            const std::string_view species = trimAscii(sign.trophy.species);
            const std::string_view missionLabel = trimAscii(sign.missionLabel);
            ScreenRow row;
            row.id = sign.actorName;
            row.title = species.empty() ? std::string("Unknown") : std::string(species);
            row.subtitle = sign.weightLabel + " | " + sign.sexLabel;
            if (!missionLabel.empty()) {
                row.subtitle += " | " + std::string(missionLabel);
            }
            row.value = sign.weightLabel;
            row.badge = "#" + std::to_string(sign.slotIndex + 1);
            row.previewAssetKey = sign.signAssetKey;
            vm.rows.push_back(std::move(row));
        }
        if (total == 0) {
            vm.summaryLines.push_back("No trophies recorded.");
        }
        return vm;
    }

    ScreenViewModel buildTrophySpeciesSummaryViewModelFor(const HunterProfileState& state,
                                                          std::string_view screenKey,
                                                          std::string_view title,
                                                          std::string_view ownerLabel,
                                                          std::string_view ownerName) const {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        const auto buckets = gallery.speciesSummaries();
        const std::string_view trimmedKey = trimAscii(screenKey);
        const std::string_view trimmedTitle = trimAscii(title);

        ScreenViewModel vm;
        vm.screenId = ScreenId::TrophyRoom;
        vm.screenKey = trimmedKey.empty() ? std::string("trophy_species_summary")
                                          : std::string(trimmedKey);
        vm.title = trimmedTitle.empty() ? std::string("Trophy Species Summary")
                                        : std::string(trimmedTitle);
        vm.creditsBadge = formatCreditsBadge(state.credits);
        vm.actions.push_back({"back", "Back", true, {}, {}});
        if (const std::string_view trimmedOwner = trimAscii(ownerName); !trimmedOwner.empty()) {
            vm.summaryLines.push_back(std::string(ownerLabel) + std::string(trimmedOwner));
        }
        vm.summaryLines.push_back("Species: " + std::to_string(buckets.size()));
        vm.summaryLines.push_back("Total trophies: " + std::to_string(gallery.totalCount()));

        vm.rows.reserve(buckets.size());
        for (const auto& b : buckets) {
            const TrophyRoomSign* sign = b.heaviest;
            if (!sign) continue;
            const std::string_view missionLabel = trimAscii(sign->missionLabel);
            ScreenRow row;
            row.id = b.key;
            row.title = b.label;
            row.subtitle = "Count: " + std::to_string(b.stats.count) +
                           " | Best: " + sign->weightLabel +
                           " | " + sign->sexLabel;
            if (!missionLabel.empty()) {
                row.subtitle += " | " + std::string(missionLabel);
            }
            row.value = sign->weightLabel;
            row.badge = std::to_string(b.stats.count) + "x";
            row.previewAssetKey = b.signAssetKey;
            vm.rows.push_back(std::move(row));
        }
        if (buckets.empty()) {
            vm.summaryLines.push_back("No trophies recorded.");
        }
        return vm;
    }

    enum class TrophyGroupKind {
        Species,
        Zone,
        Mission,
        Sex,
    };

    static std::vector<TrophyBucketSummary> collectTrophyBuckets(
        const TrophyRoomGallery& gallery, TrophyGroupKind kind) {
        switch (kind) {
            case TrophyGroupKind::Species:
                return gallery.speciesSummaries();
            case TrophyGroupKind::Zone:
                return gallery.zoneSummaries();
            case TrophyGroupKind::Mission:
                return gallery.missionSummaries();
            case TrophyGroupKind::Sex:
                return gallery.sexSummaries();
        }
        return {};
    }

    static std::string exportTrophySummaryTextFor(const HunterProfileState& state,
                                                  TrophyGroupKind kind,
                                                  std::string_view heading) {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        return TrophyRoomGallery::exportBucketSummaryText(
            collectTrophyBuckets(gallery, kind), heading);
    }

    static std::vector<TrophyBucketSnapshot> collectTrophyBucketSnapshotsFor(
        const HunterProfileState& state,
        TrophyGroupKind kind) {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        return TrophyRoomGallery::snapshotBuckets(collectTrophyBuckets(gallery, kind));
    }

    static std::optional<TrophyBucketSnapshot> findTrophyBucketSnapshotFor(
        const HunterProfileState& state,
        TrophyGroupKind kind,
        std::string_view query) {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        return TrophyRoomGallery::findBucketSnapshotByKey(
            collectTrophyBuckets(gallery, kind), query);
    }

    static std::vector<TrophyBucketSnapshot> collectRankedTrophyBucketSnapshotsFor(
        const HunterProfileState& state,
        TrophyGroupKind kind,
        TrophyBucketSortOrder order) {
        std::vector<TrophyBucketSnapshot> snapshots = collectTrophyBucketSnapshotsFor(state, kind);
        TrophyRoomGallery::sortBucketSnapshots(snapshots, order);
        return snapshots;
    }

    static std::optional<TrophyBucketSnapshot> topTrophyBucketSnapshotFor(
        const HunterProfileState& state,
        TrophyGroupKind kind,
        TrophyBucketSortOrder order) {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        return TrophyRoomGallery::topBucketSnapshot(collectTrophyBuckets(gallery, kind), order);
    }

    static std::vector<TrophyBucketSnapshot> collectTopTrophyBucketSnapshotsFor(
        const HunterProfileState& state,
        TrophyGroupKind kind,
        std::size_t maxCount,
        TrophyBucketSortOrder order) {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        return TrophyRoomGallery::takeTopBucketSnapshots(
            collectTrophyBuckets(gallery, kind), maxCount, order);
    }

    static std::string exportRankedTrophySummaryTextFor(
        const HunterProfileState& state,
        TrophyGroupKind kind,
        TrophyBucketSortOrder order,
        std::string_view heading) {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        return TrophyRoomGallery::exportRankedBucketSummaryText(
            collectTrophyBuckets(gallery, kind), order, heading);
    }

    static std::string exportTopTrophySummaryTextFor(
        const HunterProfileState& state,
        TrophyGroupKind kind,
        std::size_t maxCount,
        TrophyBucketSortOrder order,
        std::string_view heading) {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        return TrophyRoomGallery::exportTopBucketSummaryText(
            collectTrophyBuckets(gallery, kind), maxCount, order, heading);
    }

    ScreenViewModel buildTrophyGroupSummaryViewModelFor(const HunterProfileState& state,
                                                        std::string_view screenKey,
                                                        std::string_view title,
                                                        std::string_view ownerLabel,
                                                        std::string_view ownerName,
                                                        std::string_view groupCountLabel,
                                                        TrophyGroupKind kind) const {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        const auto buckets = collectTrophyBuckets(gallery, kind);
        const std::string_view trimmedKey = trimAscii(screenKey);
        const std::string_view trimmedTitle = trimAscii(title);

        ScreenViewModel vm;
        vm.screenId = ScreenId::TrophyRoom;
        vm.screenKey = trimmedKey.empty() ? std::string("trophy_group_summary")
                                          : std::string(trimmedKey);
        vm.title = trimmedTitle.empty() ? std::string("Trophy Summary")
                                        : std::string(trimmedTitle);
        vm.creditsBadge = formatCreditsBadge(state.credits);
        vm.actions.push_back({"back", "Back", true, {}, {}});
        if (const std::string_view trimmedOwner = trimAscii(ownerName); !trimmedOwner.empty()) {
            vm.summaryLines.push_back(std::string(ownerLabel) + std::string(trimmedOwner));
        }
        vm.summaryLines.push_back(std::string(groupCountLabel) + std::to_string(buckets.size()));
        vm.summaryLines.push_back("Total trophies: " + std::to_string(gallery.totalCount()));

        vm.rows.reserve(buckets.size());
        for (const auto& b : buckets) {
            const TrophyRoomSign* sign = b.heaviest;
            if (!sign) continue;
            const std::string_view trimmedSpecies = trimAscii(sign->trophy.species);
            const std::string bestSpecies =
                trimmedSpecies.empty() ? std::string("Unknown") : std::string(trimmedSpecies);
            ScreenRow row;
            row.id = b.key;
            row.title = b.label;
            row.subtitle = "Count: " + std::to_string(b.stats.count) +
                           " | Best: " + bestSpecies + " " + sign->weightLabel +
                           " | " + sign->sexLabel;
            row.value = sign->weightLabel;
            row.badge = std::to_string(b.stats.count) + "x";
            row.previewAssetKey = b.signAssetKey;
            vm.rows.push_back(std::move(row));
        }
        if (buckets.empty()) {
            vm.summaryLines.push_back("No trophies recorded.");
        }
        return vm;
    }

    enum class TrophyLocationKind {
        Zone,
        Mission,
    };

    ScreenViewModel buildTrophyLocationViewModelFor(const HunterProfileState& state,
                                                    TrophyLocationKind kind,
                                                    std::string_view query,
                                                    TrophySortOrder sort,
                                                    std::string_view screenKey,
                                                    std::string_view title,
                                                    std::string_view ownerLabel,
                                                    std::string_view ownerName) const {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        const std::vector<const TrophyRoomSign*> matched =
            (kind == TrophyLocationKind::Zone) ? gallery.signsForZone(query, sort)
                                               : gallery.signsForMission(query, sort);

        const std::string_view label = (kind == TrophyLocationKind::Zone) ? "Zone: " : "Mission: ";
        const std::string_view trimmedKey = trimAscii(screenKey);
        const std::string_view trimmedTitle = trimAscii(title);
        const std::string_view defaultTitle =
            (kind == TrophyLocationKind::Zone) ? "Zone Trophies" : "Mission Trophies";
        ScreenViewModel vm;
        vm.screenId = ScreenId::TrophyRoom;
        vm.screenKey = trimmedKey.empty() ? std::string("trophy_location")
                                          : std::string(trimmedKey);
        vm.title = trimmedTitle.empty() ? std::string(defaultTitle)
                                        : std::string(trimmedTitle);
        vm.creditsBadge = formatCreditsBadge(state.credits);
        vm.actions.push_back({"back", "Back", true, {}, {}});
        if (const std::string_view trimmedOwner = trimAscii(ownerName); !trimmedOwner.empty()) {
            vm.summaryLines.push_back(std::string(ownerLabel) + std::string(trimmedOwner));
        }
        const std::string_view trimmedQuery = trimAscii(query);
        if (!trimmedQuery.empty()) {
            vm.summaryLines.push_back(std::string(label) + std::string(trimmedQuery));
        }
        vm.summaryLines.push_back("Sort: " + std::string(sortOrderName(sort)));
        vm.summaryLines.push_back("Showing: " + std::to_string(matched.size()) + " of " +
                                  std::to_string(gallery.totalCount()));
        vm.summaryLines.push_back("Total trophies: " + std::to_string(gallery.totalCount()));

        vm.rows.reserve(matched.size());
        for (const TrophyRoomSign* sign : matched) {
            const std::string_view species = trimAscii(sign->trophy.species);
            const std::string_view missionLabel = trimAscii(sign->missionLabel);
            const std::string_view mapName = trimAscii(sign->trophy.mapName);
            ScreenRow row;
            row.id = sign->actorName;
            row.title = species.empty() ? std::string("Unknown") : std::string(species);
            row.subtitle = sign->weightLabel + " | " + sign->sexLabel;
            if (!missionLabel.empty()) {
                row.subtitle += " | " + std::string(missionLabel);
            }
            if (!mapName.empty()) {
                row.subtitle += " | " + std::string(mapName);
            }
            row.value = sign->weightLabel;
            row.badge = sign->isPersonalBestForSpecies ? "PB" : "";
            row.previewAssetKey = sign->signAssetKey;
            vm.rows.push_back(std::move(row));
        }
        if (gallery.totalCount() == 0) {
            vm.summaryLines.push_back("No trophies recorded.");
        } else if (matched.empty()) {
            vm.summaryLines.push_back("No matching trophies.");
        }
        return vm;
    }

    ScreenViewModel buildTrophyWeightSummaryViewModelFor(const HunterProfileState& state,
                                                         std::string_view screenKey,
                                                         std::string_view title,
                                                         std::string_view ownerLabel,
                                                         std::string_view ownerName) const {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        const TrophyWeightStats overall = gallery.weightStats();
        const std::string_view trimmedKey = trimAscii(screenKey);
        const std::string_view trimmedTitle = trimAscii(title);

        ScreenViewModel vm;
        vm.screenId = ScreenId::TrophyRoom;
        vm.screenKey = trimmedKey.empty() ? std::string("trophy_weight_summary")
                                          : std::string(trimmedKey);
        vm.title = trimmedTitle.empty() ? std::string("Trophy Weight Summary")
                                        : std::string(trimmedTitle);
        vm.creditsBadge = formatCreditsBadge(state.credits);
        vm.actions.push_back({"back", "Back", true, {}, {}});
        if (const std::string_view trimmedOwner = trimAscii(ownerName); !trimmedOwner.empty()) {
            vm.summaryLines.push_back(std::string(ownerLabel) + std::string(trimmedOwner));
        }
        vm.summaryLines.push_back("Total trophies: " + std::to_string(overall.count));
        if (overall.empty()) {
            vm.summaryLines.push_back("No trophies recorded.");
            return vm;
        }

        vm.summaryLines.push_back("Total weight: " + std::to_string(overall.totalWeight) + " lbs");
        vm.summaryLines.push_back("Average weight: " +
                                  formatAverageWeightLabel(overall.averageWeight));

        auto pushStatRow = [&vm](std::string id, std::string label, std::string value,
                                 std::string badge) {
            ScreenRow row;
            row.id = std::move(id);
            row.title = std::move(label);
            row.value = std::move(value);
            row.badge = std::move(badge);
            vm.rows.push_back(std::move(row));
        };
        pushStatRow("weight_total", "Total Weight",
                    std::to_string(overall.totalWeight) + " lbs", "Sum");
        pushStatRow("weight_average", "Average Weight",
                    formatAverageWeightLabel(overall.averageWeight), "Avg");
        pushStatRow("weight_range", "Weight Range",
                    std::to_string(overall.minWeight) + " - " +
                        std::to_string(overall.maxWeight) + " lbs",
                    "Min/Max");

        for (const auto& b : gallery.speciesSummaries()) {
            ScreenRow row;
            row.id = "species_weight_" + b.key;
            row.title = b.label;
            row.subtitle = "Total: " + std::to_string(b.stats.totalWeight) +
                           " lbs | Avg: " + formatAverageWeightLabel(b.stats.averageWeight) +
                           " | Range: " + std::to_string(b.stats.minWeight) + "-" +
                           std::to_string(b.stats.maxWeight) + " lbs";
            row.value = std::to_string(b.stats.count);
            row.badge = b.stats.count == 1u ? "1 trophy"
                                            : (std::to_string(b.stats.count) + " trophies");
            row.previewAssetKey = b.signAssetKey;
            vm.rows.push_back(std::move(row));
        }
        return vm;
    }

    ScreenViewModel buildTrophyOverviewViewModelFor(const HunterProfileState& state,
                                                    std::string_view screenKey,
                                                    std::string_view title,
                                                    std::string_view ownerLabel,
                                                    std::string_view ownerName) const {
        const auto gallery = TrophyRoomGallery::build(state.trophies);
        const std::size_t uniqueSpeciesCount = gallery.speciesSummaries().size();
        const std::size_t uniqueZonesCount = gallery.zoneSummaries().size();
        const std::size_t uniqueMissionsCount = gallery.missionSummaries().size();
        const TrophyRoomSign* heaviest = gallery.heaviest();
        const TrophyRoomSign* lightest = gallery.lightest();
        const std::string_view trimmedKey = trimAscii(screenKey);
        const std::string_view trimmedTitle = trimAscii(title);

        ScreenViewModel vm;
        vm.screenId = ScreenId::TrophyRoom;
        vm.screenKey = trimmedKey.empty() ? std::string("trophy_overview")
                                          : std::string(trimmedKey);
        vm.title = trimmedTitle.empty() ? std::string("Trophy Overview")
                                        : std::string(trimmedTitle);
        vm.creditsBadge = formatCreditsBadge(state.credits);
        vm.actions.push_back({"back", "Back", true, {}, {}});
        if (const std::string_view trimmedOwner = trimAscii(ownerName); !trimmedOwner.empty()) {
            vm.summaryLines.push_back(std::string(ownerLabel) + std::string(trimmedOwner));
        }
        vm.summaryLines.push_back("Total trophies: " + std::to_string(gallery.totalCount()));
        vm.summaryLines.push_back("Species: " + std::to_string(uniqueSpeciesCount) +
                                  " | Zones: " + std::to_string(uniqueZonesCount) +
                                  " | Missions: " + std::to_string(uniqueMissionsCount));

        auto pushCountRow = [&vm](std::string id, std::string label, std::size_t count) {
            ScreenRow row;
            row.id = std::move(id);
            row.title = std::move(label);
            row.value = std::to_string(count);
            row.badge = "Stat";
            vm.rows.push_back(std::move(row));
        };
        pushCountRow("overview_total", "Total Trophies", gallery.totalCount());
        pushCountRow("overview_species", "Unique Species", uniqueSpeciesCount);
        pushCountRow("overview_zones", "Unique Zones", uniqueZonesCount);
        pushCountRow("overview_missions", "Unique Missions", uniqueMissionsCount);

        if (heaviest && lightest) {
            auto pushExtremeRow = [&vm](std::string id, std::string label,
                                        std::string badge, const TrophyRoomSign& sign) {
                const std::string_view species = trimAscii(sign.trophy.species);
                const std::string_view missionLabel = trimAscii(sign.missionLabel);
                const std::string sp =
                    species.empty() ? std::string("Unknown") : std::string(species);
                ScreenRow row;
                row.id = std::move(id);
                row.title = std::move(label);
                row.subtitle = sp + " " + sign.weightLabel + " | " + sign.sexLabel;
                if (!missionLabel.empty()) {
                    row.subtitle += " | " + std::string(missionLabel);
                }
                row.value = sign.weightLabel;
                row.badge = std::move(badge);
                row.previewAssetKey = sign.signAssetKey;
                vm.rows.push_back(std::move(row));
            };
            pushExtremeRow("overview_heaviest", "Heaviest Trophy", "Max", *heaviest);
            pushExtremeRow("overview_lightest", "Lightest Trophy", "Min", *lightest);
        } else {
            vm.summaryLines.push_back("No trophies recorded.");
        }
        return vm;
    }

    TransitionResult loadLastHunterImpl(bool reportMissing) {
        const ScreenId cur = flow_.currentScreen();
        try {
            auto profile = profile::loadLastHunterProfile(store_);
            if (!profile.has_value()) {
                if (reportMissing) {
                    return failAndTrace(cur, cur, "load_last_hunter", {}, "no last hunter saved");
                }
                return TransitionResult::fail("no last hunter saved");
            }
            const std::string name = profile->name;
            const TransitionResult res = flow_.selectProfile(std::move(*profile));
            if (!res.ok) {
                return failAndTrace(cur, flow_.currentScreen(), "load_last_hunter", name, res.error);
            }
            lastStatus_ = "Loaded hunter " + name;
            recordTrace(cur, flow_.currentScreen(), "load_last_hunter", name, true, lastStatus_);
            return TransitionResult::success();
        } catch (const std::exception& ex) {
            return failAndTrace(cur, cur, "load_last_hunter", {}, ex.what());
        }
    }

    bool isSameProfileOnDisk(std::string_view a, std::string_view b) const noexcept {
        if (a == b) {
            return true;
        }
        if (a.empty() || b.empty()) {
            return false;
        }
        try {
            const auto pathA = store_.root().resolveNested({"profiles", a});
            const auto pathB = store_.root().resolveNested({"profiles", b});
            return profile::detail::sameExistingPath(pathA, pathB);
        } catch (...) {
            return false;
        }
    }

    TransitionResult failAndTrace(ScreenId from,
                                  ScreenId to,
                                  std::string_view actionId,
                                  std::string_view payload,
                                  std::string error) {
        lastStatus_ = error;
        recordTrace(from, to, actionId, payload, false, error);
        return TransitionResult::fail(std::move(error));
    }

    void recordTrace(ScreenId from,
                     ScreenId to,
                     std::string_view actionId,
                     std::string_view payload,
                     bool ok,
                     std::string_view message) const {
        if (flowTrace_ != nullptr) {
            flowTrace_->record(from, to, actionId, payload, ok, message);
        }
    }

    const profile::SandboxProfileStore& store_;
    const CareerCatalog& catalog_;
    const DinopediaCatalog* dinopedia_ = nullptr;
    const StoreAssetReport* storeAssets_ = nullptr;
    ScreenFlowTrace* flowTrace_ = nullptr;
    bool enforceEpisodeGate_ = true;
    CareerFlow flow_;
    std::optional<std::string> pendingDeleteHunter_;
    TrophySortOrder trophySortOrder_ = TrophySortOrder::SlotIndex;
    std::string trophySpeciesFilter_;
    std::optional<bool> dinopediaDietFilter_;
    std::string lastStatus_;
};

} // namespace pp::ui
