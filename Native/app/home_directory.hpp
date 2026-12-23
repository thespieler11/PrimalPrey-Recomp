#pragma once

// Home-directory discovery for PreyNative / PrimalPreyRecomp launches.
// Double-clicking the exe passes no --home, so the data folder is searched
// upward from the executable directory. Besides the legacy
// "<root>/Primal Prey/Home" layout this also recognises the packaged
// "<root>/game-data/Home" layout (Play Primal Prey.bat) and a plain
// "<root>/Home" folder.

#include <filesystem>
#include <system_error>

namespace pp {
namespace app {

inline bool isHomeDirectoryCandidate(const std::filesystem::path& p) {
    std::error_code ec;
    if (!std::filesystem::is_directory(p, ec) || ec) {
        return false;
    }
    // A real Home folder holds the maps and/or the 2D art.
    for (const char* sub : {"maps", "2d art", "2D Art", "models"}) {
        std::error_code sec;
        if (std::filesystem::is_directory(p / sub, sec) && !sec) {
            return true;
        }
    }
    return false;
}

// Walks upward from startDir looking for a Home folder. At each level the
// legacy "Primal Prey/Home" is checked first (unchanged behaviour), then
// "game-data/Home", then "Home". If nothing validates as a Home folder, the
// legacy existence-only "Primal Prey/Home" search is repeated so older
// layouts keep working exactly as before. Returns empty when nothing is found.
inline std::filesystem::path findHomeDirectoryUpward(const std::filesystem::path& startDir) {
    namespace fs = std::filesystem;
    if (startDir.empty()) {
        return {};
    }
    fs::path root = startDir;
    for (;;) {
        const fs::path candidates[3] = {
            root / "Primal Prey" / "Home",
            root / "game-data" / "Home",
            root / "Home",
        };
        for (const auto& c : candidates) {
            if (isHomeDirectoryCandidate(c)) {
                return c;
            }
        }
        const fs::path parent = root.parent_path();
        if (parent == root || parent.empty()) {
            break;
        }
        root = parent;
    }
    root = startDir;
    for (;;) {
        std::error_code ec;
        if (fs::exists(root / "Primal Prey" / "Home", ec) && !ec) {
            return root / "Primal Prey" / "Home";
        }
        const fs::path parent = root.parent_path();
        if (parent == root || parent.empty()) {
            break;
        }
        root = parent;
    }
    return {};
}

} // namespace app
} // namespace pp
