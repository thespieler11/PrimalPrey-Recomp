#pragma once

// Clean-room runtime resolver that prefers Clint's full-resolution Topaz
// upscaled assets over low-res embedded .stx textures without copying any game
// or upscaled files into the repository.
//
// Resolution priority (highest to lowest):
//   1. UprezTextureTier::TopazEmbeddedPng
//        External Topaz PNG upscales of textures that only exist embedded as
//        .stx (e.g. topaz-out-clint/embedded/<rel>.png).
//   2. UprezTextureTier::HomeExternal
//        External image files already inside Home/ (Clint's 4x Topaz JPEG/BMP
//        replacements for ground/models/skyboxes/overlays plus native Interface
//        art and fonts).
//   3. UprezTextureTier::EmbeddedStxFallback
//        Original embedded .stx texture fallback inside Home/.
//
// Portable C++17, zero <d3d11.h> dependency.

#include "texture_routing.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace pp::visuals {

enum class UprezTextureTier : std::uint8_t {
    None = 0,
    EmbeddedStxFallback = 1,
    HomeExternal = 2,
    TopazEmbeddedPng = 3,
};

inline constexpr std::string_view uprezTextureTierName(UprezTextureTier tier) noexcept {
    switch (tier) {
    case UprezTextureTier::None:                return "none";
    case UprezTextureTier::EmbeddedStxFallback: return "embedded_stx_fallback";
    case UprezTextureTier::HomeExternal:        return "home_external";
    case UprezTextureTier::TopazEmbeddedPng:    return "topaz_embedded_png";
    }
    return "none";
}

struct UprezTextureEntry {
    std::filesystem::path path;
    std::string normalizedRelStem;   // lowercase, '/' separators, no ext, no 4-digit prefix on filename
    std::string normalizedBaseStem;  // lowercase filename stem, no ext, no 4-digit prefix
    std::string extension;           // lowercase including leading '.'
    UprezTextureTier tier = UprezTextureTier::None;
    TextureVisualCategory category = TextureVisualCategory::Unknown;
};

namespace detail {

inline std::string normalizeSlashesLower(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (char c : raw) {
        if (c == '\\') {
            out.push_back('/');
        } else {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    // Collapse duplicate slashes and trim leading "./" or "/".
    std::string collapsed;
    collapsed.reserve(out.size());
    bool prevSlash = false;
    for (char c : out) {
        if (c == '/') {
            if (!prevSlash && !collapsed.empty()) {
                collapsed.push_back('/');
            }
            prevSlash = true;
        } else {
            collapsed.push_back(c);
            prevSlash = false;
        }
    }
    if (!collapsed.empty() && collapsed.back() == '/') {
        collapsed.pop_back();
    }
    if (collapsed.size() >= 2u && collapsed[0] == '.' && collapsed[1] == '/') {
        collapsed.erase(0, 2u);
    }
    return collapsed;
}

inline std::string stripExtensionLower(std::string_view path) {
    const std::size_t slash = path.find_last_of("/\\");
    const std::size_t dot = path.find_last_of('.');
    if (dot != std::string_view::npos &&
        (slash == std::string_view::npos || dot > slash)) {
        return std::string(path.substr(0, dot));
    }
    return std::string(path);
}

inline std::string lowercaseExtension(const std::filesystem::path& p) {
    return toLowerAscii(p.extension().string());
}

inline int uprezExtensionRank(std::string_view ext) noexcept {
    if (ext == ".png")  return 5;
    if (ext == ".tga")  return 4;
    if (ext == ".bmp")  return 3;
    if (ext == ".jpg")  return 2;
    if (ext == ".jpeg") return 1;
    if (ext == ".stx")  return 0;
    return -1;
}

inline bool isSupportedHomeImageExtension(std::string_view ext) noexcept {
    return ext == ".png" || ext == ".tga" || ext == ".bmp" || ext == ".jpg" || ext == ".jpeg";
}

// Normalizes a relative path into "<lower dir>/<normalized stem>" where the
// filename component has its extension and optional 4-digit archive prefix stripped.
inline std::string normalizeRelativeTextureStem(std::string_view relPath) {
    const std::string norm = stripExtensionLower(normalizeSlashesLower(relPath));
    const std::size_t slash = norm.find_last_of('/');
    const std::string base = normalizeTextureStem(norm);
    if (slash == std::string::npos) {
        return base;
    }
    return norm.substr(0, slash + 1u) + base;
}

inline std::string normalizeBaseTextureStem(std::string_view relPath) {
    return normalizeTextureStem(stripExtensionLower(normalizeSlashesLower(relPath)));
}

// Infers a TextureVisualCategory hint from the relative directory path so
// duplicate stems (Blood, Dirt, Water) resolve to the matching folder.
inline TextureVisualCategory inferCategoryFromRelPath(std::string_view normRelStem,
                                                      std::string_view normBaseStem) noexcept {
    if (normRelStem.find("2d art/particles/") != std::string_view::npos) {
        return TextureVisualCategory::Particle;
    }
    if (normRelStem.find("2d art/overlays/") != std::string_view::npos) {
        if (normBaseStem.find("footprint_") == 0u) {
            return TextureVisualCategory::FootprintDecal;
        }
        if (normBaseStem == "ripple") {
            return TextureVisualCategory::WaterRipple;
        }
        if (normBaseStem == "generic_flare" || normBaseStem == "generic_shadow") {
            return TextureVisualCategory::GenericOverlay;
        }
        return TextureVisualCategory::ImpactDecal;
    }
    if (normRelStem.find("2d art/ground textures/") != std::string_view::npos ||
        normRelStem.find("2d art/detail textures/") != std::string_view::npos) {
        return TextureVisualCategory::Terrain;
    }
    if (normRelStem.find("2d art/water textures/") != std::string_view::npos) {
        return TextureVisualCategory::WaterSurface;
    }
    if (normRelStem.find("2d art/skyboxes/") != std::string_view::npos) {
        return TextureVisualCategory::SkyboxFace;
    }
    if (normRelStem.find("models/animals/") != std::string_view::npos) {
        return TextureVisualCategory::DinoSkin;
    }
    if (normRelStem.find("models/weapons/crosshair/") != std::string_view::npos) {
        if (normBaseStem.find("crosshair") == 0u) {
            return TextureVisualCategory::CrosshairOverlay;
        }
        return TextureVisualCategory::HudOverlay;
    }
    if (normRelStem.find("models/equipment/") != std::string_view::npos) {
        if (normBaseStem.find("tsu_blip_") == 0u ||
            normBaseStem == "tsu_compass" ||
            normBaseStem == "tsu_key" ||
            normBaseStem == "tsu_map") {
            return TextureVisualCategory::TsuOverlay;
        }
        if (normBaseStem == "tsu_beam") {
            return TextureVisualCategory::EquipmentFx;
        }
        return TextureVisualCategory::Equipment;
    }
    if (normRelStem.find("models/world models/trophy signs/") != std::string_view::npos) {
        return TextureVisualCategory::TrophySign;
    }
    if (normRelStem.find("models/world models/time portal/") != std::string_view::npos) {
        return TextureVisualCategory::WorldProp;
    }
    return resolveTextureVisualRoute(normBaseStem).category;
}

inline bool isBetterUprezCandidate(const UprezTextureEntry& cand,
                                   const UprezTextureEntry& current,
                                   TextureVisualCategory preferredCategory) noexcept {
    if (preferredCategory != TextureVisualCategory::Unknown) {
        const bool candCat = (cand.category == preferredCategory);
        const bool curCat = (current.category == preferredCategory);
        if (candCat != curCat) {
            return candCat;
        }
    }
    if (cand.tier != current.tier) {
        return static_cast<std::uint8_t>(cand.tier) > static_cast<std::uint8_t>(current.tier);
    }
    const int candExt = uprezExtensionRank(cand.extension);
    const int curExt = uprezExtensionRank(current.extension);
    if (candExt != curExt) {
        return candExt > curExt;
    }
    return cand.normalizedRelStem < current.normalizedRelStem;
}

} // namespace detail

// Reads PREY_TOPAZ_EMBEDDED_ROOT from the environment if set.
// Never assumes or embeds a hardcoded machine-specific path.
[[nodiscard]] inline std::filesystem::path discoverTopazEmbeddedRootFromEnv() {
#if defined(_MSC_VER)
    char* raw = nullptr;
    std::size_t len = 0u;
    if (_dupenv_s(&raw, &len, "PREY_TOPAZ_EMBEDDED_ROOT") == 0 && raw != nullptr && len > 0u) {
        std::filesystem::path p(raw);
        std::free(raw);
        std::error_code ec;
        if (std::filesystem::is_directory(p, ec)) {
            return p;
        }
    }
    if (raw != nullptr) {
        std::free(raw);
    }
#else
    if (const char* raw = std::getenv("PREY_TOPAZ_EMBEDDED_ROOT")) {
        if (raw[0] != '\0') {
            std::filesystem::path p(raw);
            std::error_code ec;
            if (std::filesystem::is_directory(p, ec)) {
                return p;
            }
        }
    }
#endif
    return {};
}

class UprezTextureIndex {
public:
    void clear() noexcept {
        entries_.clear();
        byRelStem_.clear();
        byBaseStem_.clear();
        topazEmbeddedCount_ = 0u;
        homeExternalCount_ = 0u;
        embeddedStxCount_ = 0u;
    }

    // Scans optional Home/ and Topaz embedded-STX PNG directories (non-symlink
    // regular files only) in deterministic sorted order.
    std::size_t buildFromDirectories(const std::filesystem::path& homeRoot,
                                     const std::filesystem::path& topazEmbeddedRoot = {}) {
        clear();

        std::vector<UprezTextureEntry> collected;
        scanDirectory(topazEmbeddedRoot, true, collected);
        scanDirectory(homeRoot, false, collected);

        std::sort(collected.begin(), collected.end(),
                  [](const UprezTextureEntry& a, const UprezTextureEntry& b) {
                      if (a.normalizedRelStem != b.normalizedRelStem) {
                          return a.normalizedRelStem < b.normalizedRelStem;
                      }
                      if (a.tier != b.tier) {
                          return static_cast<std::uint8_t>(a.tier) >
                                 static_cast<std::uint8_t>(b.tier);
                      }
                      return detail::uprezExtensionRank(a.extension) >
                             detail::uprezExtensionRank(b.extension);
                  });

        entries_ = std::move(collected);
        for (std::size_t i = 0u; i < entries_.size(); ++i) {
            const UprezTextureEntry& e = entries_[i];
            if (e.tier == UprezTextureTier::TopazEmbeddedPng) {
                ++topazEmbeddedCount_;
            } else if (e.tier == UprezTextureTier::HomeExternal) {
                ++homeExternalCount_;
            } else if (e.tier == UprezTextureTier::EmbeddedStxFallback) {
                ++embeddedStxCount_;
            }
            byRelStem_[e.normalizedRelStem].push_back(i);
            byBaseStem_[e.normalizedBaseStem].push_back(i);
        }
        return entries_.size();
    }

    // Resolves the highest-resolution texture asset matching stxOrRelPath.
    // Returns nullptr if no matching asset exists in the index.
    [[nodiscard]] const UprezTextureEntry* resolve(
        std::string_view stxOrRelPath,
        TextureVisualCategory preferredCategory = TextureVisualCategory::Unknown) const noexcept {
        if (stxOrRelPath.empty() || entries_.empty()) {
            return nullptr;
        }
        const std::string relStem = detail::normalizeRelativeTextureStem(stxOrRelPath);
        const std::string baseStem = detail::normalizeBaseTextureStem(stxOrRelPath);
        const TextureVisualCategory catHint =
            (preferredCategory != TextureVisualCategory::Unknown)
                ? preferredCategory
                : detail::inferCategoryFromRelPath(relStem, baseStem);

        // 1. Exact relative path match (highest priority).
        if (!relStem.empty()) {
            const auto relIt = byRelStem_.find(relStem);
            if (relIt != byRelStem_.end() && !relIt->second.empty()) {
                const UprezTextureEntry* best = &entries_[relIt->second[0]];
                for (std::size_t k = 1u; k < relIt->second.size(); ++k) {
                    const UprezTextureEntry& cand = entries_[relIt->second[k]];
                    if (detail::isBetterUprezCandidate(cand, *best, TextureVisualCategory::Unknown)) {
                        best = &cand;
                    }
                }
                return best;
            }
        }

        // 2. Basename stem match (disambiguated by category hint, then tier & format).
        if (!baseStem.empty()) {
            const auto baseIt = byBaseStem_.find(baseStem);
            if (baseIt != byBaseStem_.end() && !baseIt->second.empty()) {
                const UprezTextureEntry* best = &entries_[baseIt->second[0]];
                for (std::size_t k = 1u; k < baseIt->second.size(); ++k) {
                    const UprezTextureEntry& cand = entries_[baseIt->second[k]];
                    if (detail::isBetterUprezCandidate(cand, *best, catHint)) {
                        best = &cand;
                    }
                }
                return best;
            }
        }
        return nullptr;
    }

    [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }
    [[nodiscard]] std::size_t totalCount() const noexcept { return entries_.size(); }
    [[nodiscard]] std::size_t topazEmbeddedCount() const noexcept { return topazEmbeddedCount_; }
    [[nodiscard]] std::size_t homeExternalCount() const noexcept { return homeExternalCount_; }
    [[nodiscard]] std::size_t embeddedStxCount() const noexcept { return embeddedStxCount_; }
    [[nodiscard]] const std::vector<UprezTextureEntry>& entries() const noexcept { return entries_; }

private:
    static void scanDirectory(const std::filesystem::path& root,
                              bool isTopazEmbeddedRoot,
                              std::vector<UprezTextureEntry>& out) {
        if (root.empty()) {
            return;
        }
        std::error_code ec;
        if (!std::filesystem::is_directory(root, ec) || ec) {
            return;
        }
        const auto opts = std::filesystem::directory_options::skip_permission_denied;
        for (std::filesystem::recursive_directory_iterator it(root, opts, ec), end;
             !ec && it != end; it.increment(ec)) {
            std::error_code stEc;
            const std::filesystem::file_status st = std::filesystem::symlink_status(it->path(), stEc);
            if (stEc || std::filesystem::is_symlink(st) || !std::filesystem::is_regular_file(st)) {
                continue;
            }
            const std::string ext = detail::lowercaseExtension(it->path());
            UprezTextureTier tier = UprezTextureTier::None;
            if (isTopazEmbeddedRoot) {
                if (ext == ".png") {
                    tier = UprezTextureTier::TopazEmbeddedPng;
                } else {
                    continue;
                }
            } else {
                if (detail::isSupportedHomeImageExtension(ext)) {
                    tier = UprezTextureTier::HomeExternal;
                } else if (ext == ".stx") {
                    tier = UprezTextureTier::EmbeddedStxFallback;
                } else {
                    continue;
                }
            }

            std::error_code relEc;
            const std::filesystem::path rel = std::filesystem::relative(it->path(), root, relEc);
            if (relEc || rel.empty()) {
                continue;
            }
            const std::string relStr = rel.generic_string();
            const std::string normRelStem = detail::normalizeRelativeTextureStem(relStr);
            const std::string normBaseStem = detail::normalizeBaseTextureStem(relStr);
            if (normRelStem.empty() || normBaseStem.empty()) {
                continue;
            }

            UprezTextureEntry entry{};
            entry.path = it->path();
            entry.normalizedRelStem = normRelStem;
            entry.normalizedBaseStem = normBaseStem;
            entry.extension = ext;
            entry.tier = tier;
            entry.category = detail::inferCategoryFromRelPath(normRelStem, normBaseStem);
            out.push_back(std::move(entry));
        }
    }

    std::vector<UprezTextureEntry> entries_;
    std::unordered_map<std::string, std::vector<std::size_t>> byRelStem_;
    std::unordered_map<std::string, std::vector<std::size_t>> byBaseStem_;
    std::size_t topazEmbeddedCount_ = 0u;
    std::size_t homeExternalCount_ = 0u;
    std::size_t embeddedStxCount_ = 0u;
};

} // namespace pp::visuals
