#pragma once
#include "controller_profile.hpp"
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>

namespace pp::input {

inline constexpr int currentProfileVersion = 4;

struct StoredProfile {
    ControllerProfile profile;
    std::uint64_t generation;
    int version;
};

// Caller supplies an existing, private per-player directory. These are
// settings only. Keep this directory separate from game and Steam files.
StoredProfile loadProfile(const std::filesystem::path& root, std::uint64_t generation);

// Only the existing file envelope was recognized. Never interpret a newer
// version's bindings or assume it can safely be replaced by this build.
struct NewerProfile {
    std::uint64_t generation;
    int version;
    std::uint32_t checksum;
    bool operator==(const NewerProfile& other) const {
        return generation == other.generation && version == other.version && checksum == other.checksum;
    }
};

struct ProfileUpgradeRequired : std::runtime_error {
    explicit ProfileUpgradeRequired(NewerProfile info)
        : std::runtime_error("Newer controller settings found. Open them with a compatible build."),
          newer(info) {}
    NewerProfile newer;
};

struct ProfileScan {
    std::optional<StoredProfile> latest;
    std::size_t skipped = 0; // newer generations which could not be verified
    std::uint64_t newest = 0; // includes incomplete reservations and gaps in numbering
    std::optional<NewerProfile> newer{}; // newest protected generation above latest
    bool sameRevision(const ProfileScan& other) const;
};
ProfileScan scanProfiles(const std::filesystem::path& root);

struct ProfileConflict : std::runtime_error {
    ProfileConflict() : std::runtime_error("Controller settings changed. Reopen before applying edits.") {}
};

// Pass the scan that the user reviewed. Omitting it skips the conflict check
// but still refuses to publish over a recognized newer format.
StoredProfile saveProfile(const std::filesystem::path& root, const ControllerProfile& profile,
                          const ProfileScan* expected = nullptr);

} // namespace pp::input
