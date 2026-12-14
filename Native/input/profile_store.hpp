#pragma once
#include "controller_profile.hpp"
#include <filesystem>
#include <optional>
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
StoredProfile saveProfile(const std::filesystem::path& root, const ControllerProfile& profile);
StoredProfile loadProfile(const std::filesystem::path& root, std::uint64_t generation);

struct ProfileScan {
    std::optional<StoredProfile> latest;
    std::size_t skipped = 0; // newer generations which could not be verified
};
ProfileScan scanProfiles(const std::filesystem::path& root);

} // namespace pp::input
