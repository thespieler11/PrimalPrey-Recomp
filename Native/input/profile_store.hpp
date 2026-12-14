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

struct ProfileScan {
    std::optional<StoredProfile> latest;
    std::size_t skipped = 0; // newer generations which could not be verified
    std::uint64_t newest = 0; // includes incomplete reservations and gaps in numbering
    bool sameRevision(const ProfileScan& other) const;
};
ProfileScan scanProfiles(const std::filesystem::path& root);

struct ProfileConflict : std::runtime_error {
    ProfileConflict() : std::runtime_error("Controller settings changed. Reopen before applying edits.") {}
};

// Pass the scan that the user reviewed. Omitting it is an unconditional append.
StoredProfile saveProfile(const std::filesystem::path& root, const ControllerProfile& profile,
                          const ProfileScan* expected = nullptr);

} // namespace pp::input
