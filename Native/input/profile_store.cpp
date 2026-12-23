#include "profile_store.hpp"
#include <algorithm>
#include <charconv>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <mutex>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace pp::input {
namespace {
namespace fs = std::filesystem;
constexpr std::string_view prefix = "pad-profile-";
std::mutex publication;

void require(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

fs::path directory(const fs::path& root, std::uint64_t id) {
    return root / (std::string(prefix) + std::to_string(id));
}

std::vector<std::uint64_t> generations(const fs::path& root) {
    std::vector<std::uint64_t> ids;
    for (const auto& entry : fs::directory_iterator(root)) {
        const auto utf8 = entry.path().filename().u8string();
        const std::string name(utf8.begin(), utf8.end());
        if (name.compare(0, prefix.size(), prefix) != 0) continue;
        const auto end = name.data() + name.size();
        std::uint64_t id = 0;
        const auto result = std::from_chars(name.data() + prefix.size(), end, id);
        if (result.ec == std::errc{} && result.ptr == end && id &&
            name[prefix.size()] != '0') ids.push_back(id);
    }
    std::sort(ids.rbegin(), ids.rend());
    return ids;
}

std::string_view label(Action action) {
    for (const auto& route : routes)
        if (route.initial == action) return route.actionName;
    if (action == Action::None) return "Unbound";
    throw std::invalid_argument("Unsupported controller action");
}

// Detect accidental edits or partial data, not intended for authentication.
std::uint32_t checksum(std::string_view bytes) {
    std::uint32_t value = 2166136261u;
    for (unsigned char c : bytes) value = (value ^ c) * 16777619u;
    return value;
}

std::string encode(const ControllerProfile& p, int version = currentProfileVersion) {
    p.validate();
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::setprecision(std::numeric_limits<float>::max_digits10)
           << "PP-Controller " << version << '\n'
           << "MoveDeadzone " << p.sticks.moveDeadzone << '\n'
           << "LookDeadzone " << p.sticks.lookDeadzone << '\n'
           << "Yaw " << p.sticks.yawPerSecond << '\n'
           << "Pitch " << p.sticks.pitchPerSecond << '\n'
           << "InvertY " << p.sticks.invertStickY << '\n'
           << "Swap " << p.sticks.swapSticks << '\n';
    if (version >= 2)
        stream << "LTRelease " << p.triggers.left.release << '\n'
               << "LTPress " << p.triggers.left.press << '\n'
               << "RTRelease " << p.triggers.right.release << '\n'
               << "RTPress " << p.triggers.right.press << '\n';
    if (version >= 3)
        stream << "MoveCurve " << index(p.sticks.moveCurve) << '\n'
               << "LookCurve " << index(p.sticks.lookCurve) << '\n';
    if (version >= 4)
        stream << "ToggleWalk " << p.toggleWalk << '\n'
               << "ToggleCrouch " << p.toggleCrouch << '\n';
    for (std::size_t i = 0; i < routeCount; ++i)
        stream << routes[i].name << ' ' << label(p.bindings[i]) << '\n';
    const auto body = stream.str();
    return body + "FNV1a " + std::to_string(checksum(body)) + "\n";
}

StoredProfile readFile(const fs::path& file, std::uint64_t generation) {
    require(fs::is_regular_file(fs::symlink_status(file)), "Missing profile file");
    std::ifstream input(file, std::ios::binary);
    char buffer[4097];
    input.read(buffer, sizeof(buffer));
    require(input.eof() && !input.bad(), "Profile unreadable or too large");
    const std::string bytes(buffer, static_cast<std::size_t>(input.gcount()));
    std::istringstream stream(bytes);
    stream.imbue(std::locale::classic());
    const auto field = [&](std::string_view key, auto& value) {
        std::string name;
        require((stream >> name >> value) && name == key, "Invalid profile field");
    };
    int version;
    field("PP-Controller", version);
    if (version > currentProfileVersion) {
        // Validate only the common header and checksum. A stale checksum
        // (for example a damaged version digit) is still ordinary corruption.
        const auto header = "PP-Controller " + std::to_string(version) + "\n";
        const auto footer = bytes.rfind("\nFNV1a ");
        if (bytes.compare(0, header.size(), header) == 0 && footer != std::string::npos) {
            const auto digest = checksum(std::string_view(bytes).substr(0, footer + 1));
            if (bytes.substr(footer + 1) == "FNV1a " + std::to_string(digest) + "\n")
                throw ProfileUpgradeRequired({generation, version, digest});
        }
    }
    require(version >= 1 && version <= currentProfileVersion, "Unsupported controller profile version");
    ControllerProfile p;
    field("MoveDeadzone", p.sticks.moveDeadzone);
    field("LookDeadzone", p.sticks.lookDeadzone);
    field("Yaw", p.sticks.yawPerSecond);
    field("Pitch", p.sticks.pitchPerSecond);
    field("InvertY", p.sticks.invertStickY);
    field("Swap", p.sticks.swapSticks);
    if (version >= 2) {
        field("LTRelease", p.triggers.left.release);
        field("LTPress", p.triggers.left.press);
        field("RTRelease", p.triggers.right.release);
        field("RTPress", p.triggers.right.press);
    }
    if (version >= 3) {
        int move, look;
        field("MoveCurve", move);
        field("LookCurve", look);
        p.sticks.moveCurve = static_cast<StickCurve>(move);
        p.sticks.lookCurve = static_cast<StickCurve>(look);
    }
    if (version >= 4) {
        field("ToggleWalk", p.toggleWalk);
        field("ToggleCrouch", p.toggleCrouch);
    }
    for (std::size_t i = 0; i < routeCount; ++i) {
        std::string name;
        field(routes[i].name, name);
        auto action = Action::Count;
        if (name == "Unbound") action = Action::None;
        for (const auto& route : routes)
            if (route.actionName == name) action = route.initial;
        require(ControllerProfile::allows(i, action), "Invalid saved action");
        p.bindings[i] = action;
    }
    // Canonical re-encoding checks field order, checksum and end of file.
    require(encode(p, version) == bytes, "Profile checksum or format mismatch");
    return {p, generation, version};
}

} // namespace

bool ProfileScan::sameRevision(const ProfileScan& other) const {
    if (newest != other.newest || skipped != other.skipped || !(newer == other.newer) ||
        latest.has_value() != other.latest.has_value()) return false;
    if (!latest) return true;
    return latest->generation == other.latest->generation &&
           encode(latest->profile, latest->version) == encode(other.latest->profile, other.latest->version);
}

StoredProfile loadProfile(const fs::path& root, std::uint64_t generation) {
    const auto dir = directory(root, generation);
    require(generation && fs::is_directory(fs::symlink_status(dir)), "Missing profile generation");
    return readFile(dir / "controls.txt", generation);
}

static ProfileScan scanUnlocked(const fs::path& root) {
    ProfileScan scan;
    for (auto id : generations(root)) {
        if (!scan.newest) scan.newest = id;
        try {
            scan.latest = loadProfile(root, id);
            break;
        } catch (const ProfileUpgradeRequired& error) {
            if (!scan.newer) scan.newer = error.newer;
            ++scan.skipped;
        } catch (const std::runtime_error&) {
            ++scan.skipped;
        } catch (const std::invalid_argument&) {
            ++scan.skipped;
        }
    }
    return scan;
}

ProfileScan scanProfiles(const fs::path& root) {
    // A recovery prompt should never see an in-process writer halfway through publication.
    std::lock_guard<std::mutex> guard(publication);
    return scanUnlocked(root);
}

StoredProfile saveProfile(const fs::path& root, const ControllerProfile& profile,
                          const ProfileScan* expected) {
    const auto bytes = encode(profile);
    std::lock_guard<std::mutex> guard(publication);
    const auto current = scanUnlocked(root);
    if (expected && !expected->sameRevision(current)) throw ProfileConflict();
    if (current.newer) throw ProfileUpgradeRequired(*current.newer);
    // Reserve exactly the checked successor. Never retry against a newer head.
    const auto id = current.newest + 1;
    require(id != 0, "Profile generation exhausted");
    const auto dir = directory(root, id);
    if (!fs::create_directory(dir)) throw ProfileConflict();
    const auto staging = dir / "controls.partial";
    std::ofstream file;
    file.exceptions(std::ios::failbit | std::ios::badbit);
    file.open(staging, std::ios::binary);
    file << bytes;
    file.close();
    const auto checked = readFile(staging, id);
    require(checked.version == currentProfileVersion && encode(checked.profile) == bytes,
            "Controller profile readback failed");
    fs::rename(staging, dir / "controls.txt");
    return checked;
}
} // namespace pp::input
