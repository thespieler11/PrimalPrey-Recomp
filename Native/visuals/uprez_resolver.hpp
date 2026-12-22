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
#include <fstream>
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

struct UprezImageDimensions {
    std::uint32_t width = 0u;
    std::uint32_t height = 0u;
    bool valid = false;
};

struct UprezTextureEntry {
    std::filesystem::path path;
    std::string normalizedRelStem;   // lowercase, '/' separators, no ext, no 4-digit prefix on filename
    std::string normalizedBaseStem;  // lowercase filename stem, no ext, no 4-digit prefix
    std::string extension;           // lowercase including leading '.'
    UprezTextureTier tier = UprezTextureTier::None;
    TextureVisualCategory category = TextureVisualCategory::Unknown;
    UprezImageDimensions dimensions{};

    [[nodiscard]] bool isUprez() const noexcept {
        return tier == UprezTextureTier::TopazEmbeddedPng ||
               tier == UprezTextureTier::HomeExternal;
    }
};

// Lightweight header-only image dimension reader (PNG IHDR, BMP DIB, TGA header, JPEG SOF)
// so tests and live loaders can verify full uprez resolution without WIC/D3D11.

[[nodiscard]] inline UprezImageDimensions readUprezImageDimensions(
    const std::filesystem::path& path) {
    UprezImageDimensions out{};
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) {
        return out;
    }
    unsigned char header[32]{};
    in.read(reinterpret_cast<char*>(header), sizeof(header));
    const std::streamsize n = in.gcount();
    if (n >= 24 &&
        header[0] == 0x89 && header[1] == 'P' && header[2] == 'N' && header[3] == 'G' &&
        header[4] == 0x0D && header[5] == 0x0A && header[6] == 0x1A && header[7] == 0x0A &&
        header[12] == 'I' && header[13] == 'H' && header[14] == 'D' && header[15] == 'R') {
        out.width = (static_cast<std::uint32_t>(header[16]) << 24u) |
                    (static_cast<std::uint32_t>(header[17]) << 16u) |
                    (static_cast<std::uint32_t>(header[18]) << 8u) |
                    static_cast<std::uint32_t>(header[19]);
        out.height = (static_cast<std::uint32_t>(header[20]) << 24u) |
                     (static_cast<std::uint32_t>(header[21]) << 16u) |
                     (static_cast<std::uint32_t>(header[22]) << 8u) |
                     static_cast<std::uint32_t>(header[23]);
        out.valid = (out.width > 0u && out.height > 0u);
        return out;
    }
    if (n >= 26 && header[0] == 'B' && header[1] == 'M') {
        const std::int32_t w =
            static_cast<std::int32_t>(static_cast<std::uint32_t>(header[18]) |
                                      (static_cast<std::uint32_t>(header[19]) << 8u) |
                                      (static_cast<std::uint32_t>(header[20]) << 16u) |
                                      (static_cast<std::uint32_t>(header[21]) << 24u));
        const std::int32_t h =
            static_cast<std::int32_t>(static_cast<std::uint32_t>(header[22]) |
                                      (static_cast<std::uint32_t>(header[23]) << 8u) |
                                      (static_cast<std::uint32_t>(header[24]) << 16u) |
                                      (static_cast<std::uint32_t>(header[25]) << 24u));
        const std::uint32_t absH = (h < 0) ? static_cast<std::uint32_t>(-static_cast<std::int64_t>(h))
                                           : static_cast<std::uint32_t>(h);
        if (w > 0 && absH > 0u) {
            out.width = static_cast<std::uint32_t>(w);
            out.height = absH;
            out.valid = true;
        }
        return out;
    }
    if (n >= 4 && header[0] == 0xFF && header[1] == 0xD8) {
        in.clear();
        in.seekg(2, std::ios::beg);
        while (in.good()) {
            int b = in.get();
            if (b != 0xFF) {
                break;
            }
            while (b == 0xFF) {
                b = in.get();
            }
            if (b == EOF || b == 0xD9 || b == 0xDA) {
                break;
            }
            if (b == 0x01 || (b >= 0xD0 && b <= 0xD7)) {
                continue;
            }
            unsigned char lenBuf[2]{};
            if (!in.read(reinterpret_cast<char*>(lenBuf), 2)) {
                break;
            }
            const std::uint16_t segLen =
                static_cast<std::uint16_t>((static_cast<std::uint16_t>(lenBuf[0]) << 8u) | lenBuf[1]);
            if (segLen < 2u) {
                break;
            }
            if (b == 0xC0 || b == 0xC1 || b == 0xC2) {
                unsigned char sof[5]{};
                if (segLen >= 7u && in.read(reinterpret_cast<char*>(sof), 5)) {
                    out.height = (static_cast<std::uint32_t>(sof[1]) << 8u) | sof[2];
                    out.width = (static_cast<std::uint32_t>(sof[3]) << 8u) | sof[4];
                    out.valid = (out.width > 0u && out.height > 0u);
                }
                break;
            }
            in.seekg(static_cast<std::streamoff>(segLen - 2u), std::ios::cur);
        }
        return out;
    }
    if (n >= 18) {
        const unsigned char colorMapType = header[1];
        const unsigned char imageType = header[2];
        const bool isTgaType = (imageType == 1u || imageType == 2u || imageType == 3u ||
                                imageType == 9u || imageType == 10u || imageType == 11u);
        const bool validColorMap = (colorMapType == 0u || colorMapType == 1u);
        const unsigned char bpp = header[16];
        const bool validBpp = (bpp == 8u || bpp == 15u || bpp == 16u || bpp == 24u || bpp == 32u);
        const std::string ext = detail::toLowerAscii(path.extension().string());
        if (ext == ".tga" && isTgaType && validColorMap && validBpp) {
            const std::uint32_t w = static_cast<std::uint32_t>(header[12]) |
                                    (static_cast<std::uint32_t>(header[13]) << 8u);
            const std::uint32_t h = static_cast<std::uint32_t>(header[14]) |
                                    (static_cast<std::uint32_t>(header[15]) << 8u);
            if (w > 0u && h > 0u) {
                out.width = w;
                out.height = h;
                out.valid = true;
            }
            return out;
        }
    }
    return out;
}

namespace detail {

inline std::string normalizeSlashesLower(std::string_view raw) {
    if (raw.size() >= 5u &&
        (raw[0] == 'f' || raw[0] == 'F') &&
        (raw[1] == 'i' || raw[1] == 'I') &&
        (raw[2] == 'l' || raw[2] == 'L') &&
        (raw[3] == 'e' || raw[3] == 'E') &&
        raw[4] == ';') {
        raw.remove_prefix(5u);
    }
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

inline std::string extractRawFileStemLower(std::string_view path) {
    const std::string rawNorm = normalizeSlashesLower(path);
    const std::size_t rawSlash = rawNorm.find_last_of('/');
    std::string_view filePart = (rawSlash == std::string::npos)
                                    ? std::string_view(rawNorm)
                                    : std::string_view(rawNorm).substr(rawSlash + 1u);
    if (filePart.size() >= 5u && filePart.compare(0u, 5u, "file;") == 0) {
        filePart.remove_prefix(5u);
    }
    return stripExtensionLower(filePart);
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

// Matches a normalized relative folder segment either at the root ("<dir>") or
// nested beneath a parent directory (e.g. "2d art/<dir>").
inline bool hasRelDirSegment(std::string_view normRelStem,
                             std::string_view dirWithSlash) noexcept {
    if (normRelStem.size() >= dirWithSlash.size() &&
        normRelStem.compare(0u, dirWithSlash.size(), dirWithSlash) == 0) {
        return true;
    }
    const std::size_t pos = normRelStem.find(dirWithSlash);
    return pos != std::string_view::npos && pos > 0u && normRelStem[pos - 1u] == '/';
}

// Infers a TextureVisualCategory hint from the relative directory path so
// duplicate stems (Blood, Dirt, Water) resolve to the matching folder in both
// extracted corpus ("2d art/...") and ISO /Setup/Home/ layouts.
inline TextureVisualCategory inferCategoryFromRelPath(std::string_view normRelStem,
                                                      std::string_view normBaseStem,
                                                      std::string_view rawFileStem = {}) noexcept {
    if (hasRelDirSegment(normRelStem, "particles/")) {
        return TextureVisualCategory::Particle;
    }
    if (hasRelDirSegment(normRelStem, "overlays/")) {
        if (normBaseStem.find("footprint_") == 0u) {
            return TextureVisualCategory::FootprintDecal;
        }
        if (normBaseStem == "ripple" || normBaseStem == "ripple_mask") {
            return TextureVisualCategory::WaterRipple;
        }
        if (normBaseStem == "generic_flare" || normBaseStem == "generic_shadow") {
            return TextureVisualCategory::GenericOverlay;
        }
        if (normBaseStem == "thermal" || normBaseStem == "night_vision_overlay") {
            return TextureVisualCategory::OpticsOverlay;
        }
        return TextureVisualCategory::ImpactDecal;
    }
    if (hasRelDirSegment(normRelStem, "ground textures/") ||
        hasRelDirSegment(normRelStem, "detail textures/")) {
        return TextureVisualCategory::Terrain;
    }
    if (hasRelDirSegment(normRelStem, "water textures/")) {
        return TextureVisualCategory::WaterSurface;
    }
    if (hasRelDirSegment(normRelStem, "skyboxes/")) {
        return TextureVisualCategory::SkyboxFace;
    }
    if (normRelStem.find("models/animals/") != std::string_view::npos) {
        return TextureVisualCategory::DinoSkin;
    }
    if (normRelStem.find("models/weapons/crosshair/") != std::string_view::npos) {
        if (normBaseStem.find("crosshair") == 0u ||
            normBaseStem.find("v_crosshair") == 0u) {
            return TextureVisualCategory::CrosshairOverlay;
        }
        return TextureVisualCategory::HudOverlay;
    }
    if (normRelStem.find("models/equipment/") != std::string_view::npos) {
        if (normBaseStem.find("tsu_blip_") == 0u ||
            normBaseStem == "tsu_compass" ||
            normBaseStem == "tsu_key" ||
            normBaseStem.find("tsu_key_") == 0u ||
            normBaseStem == "tsu_map") {
            return TextureVisualCategory::TsuOverlay;
        }
        if (normBaseStem == "tsu_beam" ||
            normBaseStem == "stasis_effect" ||
            normBaseStem == "stasis_effect_ring") {
            return TextureVisualCategory::EquipmentFx;
        }
        if (normBaseStem == "thermal" || normBaseStem == "night_vision_overlay") {
            return TextureVisualCategory::OpticsOverlay;
        }
        if (normBaseStem == "crosshair_binoculars" || normBaseStem == "crosshair_scope") {
            return TextureVisualCategory::CrosshairOverlay;
        }
        return TextureVisualCategory::Equipment;
    }
    if (normRelStem.find("models/world models/trophy signs/") != std::string_view::npos) {
        if (normBaseStem == "kiosk_pedestal" || normBaseStem == "kiosk_pedastal" ||
            normBaseStem == "kiosk_screen") {
            return TextureVisualCategory::WorldProp;
        }
        return TextureVisualCategory::TrophySign;
    }
    if (normRelStem.find("models/world models/time portal/") != std::string_view::npos ||
        normRelStem.find("models/world models/nest/") != std::string_view::npos) {
        return TextureVisualCategory::WorldProp;
    }
    if (!rawFileStem.empty()) {
        const TextureVisualCategory rawRouted = resolveTextureVisualRoute(rawFileStem).category;
        if (rawRouted != TextureVisualCategory::Unknown) {
            return rawRouted;
        }
    }
    const TextureVisualCategory routed = resolveTextureVisualRoute(normBaseStem).category;
    if (routed != TextureVisualCategory::Unknown) {
        return routed;
    }
    if (normBaseStem.find("tsu_key_") == 0u ||
        normBaseStem.find("tsu_blip_") == 0u) {
        return TextureVisualCategory::TsuOverlay;
    }
    if (normBaseStem.find("crosshair") == 0u ||
        normBaseStem.find("v_crosshair") == 0u) {
        return TextureVisualCategory::CrosshairOverlay;
    }
    if (normBaseStem.find("reticle_") == 0u ||
        normBaseStem.find("v_reticle_") == 0u ||
        normBaseStem.find("bar_right_") == 0u ||
        normBaseStem.find("v_bar_right_") == 0u ||
        normBaseStem.find("bar_left_") == 0u ||
        normBaseStem.find("v_bar_left_") == 0u ||
        normBaseStem.find("icon_") == 0u ||
        normBaseStem.find("v_icon_") == 0u) {
        return TextureVisualCategory::HudOverlay;
    }
    if (normRelStem.find("models/weapons/") != std::string_view::npos) {
        if (normBaseStem == "railgun_projectile" || normBaseStem == "raillgun_projectile") {
            return TextureVisualCategory::ProjectileFx;
        }
        return TextureVisualCategory::Weapon;
    }
    return TextureVisualCategory::Unknown;
}

inline std::string stripSeparatorsLower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == ' ' || c == '_' || c == '-' || c == '\t') {
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

inline std::string_view canonicalEquipmentStemForCompact(std::string_view compact) noexcept {
    if (compact == "callbox" || compact == "sdecallbox" ||
        compact == "usecallbox") {
        return "call_box";
    }
    if (compact == "dinobait" || compact == "bait" ||
        compact == "sdedinobait" || compact == "usebait") {
        return "dino_bait";
    }
    if (compact == "stasismine" || compact == "mine" ||
        compact == "sdestasismine" || compact == "usestasismine") {
        return "stasis_mine";
    }
    if (compact == "coverscent" || compact == "sdecoverscent") {
        return "cover_scent";
    }
    if (compact == "nightvision" || compact == "nightvisionbinocs" ||
        compact == "sdenightvision" || compact == "usenightvision") {
        return "night_vision";
    }
    if (compact == "thermaloptics" || compact == "thermal" ||
        compact == "themaloptics" || compact == "usethermal" ||
        compact == "sdethermaloptics" || compact == "sdethermal") {
        return "thermal_optics";
    }
    if (compact == "weaponscope" || compact == "normalscope" ||
        compact == "sdeweaponscope" || compact == "sdescope" ||
        compact == "usescope") {
        return "scope";
    }
    if (compact == "binoculars" || compact == "binoc" || compact == "sdebinoc" ||
        compact == "sdebinoculars" || compact == "usebinoculars") {
        return "binoculars";
    }
    if (compact == "mappingdevice" || compact == "sdemappingdevice") {
        return "tsu";
    }
    return {};
}

inline bool isViewmodelRoutableNonWeaponCategory(TextureVisualCategory c) noexcept {
    return c == TextureVisualCategory::Equipment ||
           c == TextureVisualCategory::EquipmentFx ||
           c == TextureVisualCategory::TsuOverlay ||
           c == TextureVisualCategory::CrosshairOverlay ||
           c == TextureVisualCategory::OpticsOverlay ||
           c == TextureVisualCategory::HudOverlay ||
           c == TextureVisualCategory::ProjectileFx ||
           c == TextureVisualCategory::MuzzleFlash ||
           c == TextureVisualCategory::RailTrail;
}

inline bool isMenuOrInterfaceRelPath(std::string_view normRelStem) noexcept {
    return normRelStem.rfind("2d/", 0u) == 0u ||
           normRelStem.find("/2d/") != std::string_view::npos ||
           normRelStem.rfind("interface/", 0u) == 0u ||
           normRelStem.find("/interface/") != std::string_view::npos ||
           normRelStem.rfind("menus/", 0u) == 0u ||
           normRelStem.find("/menus/") != std::string_view::npos ||
           normRelStem.rfind("ui/", 0u) == 0u ||
           normRelStem.find("/ui/") != std::string_view::npos ||
           normRelStem.rfind("2d art/interface/", 0u) == 0u ||
           normRelStem.find("/2d art/interface/") != std::string_view::npos;
}

inline bool isBackupAssetRelPath(std::string_view normRelStem) noexcept {
    return normRelStem.find("/bak_crosshair/") != std::string_view::npos ||
           normRelStem.rfind("bak_crosshair/", 0u) == 0u;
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
    const bool candBackup = isBackupAssetRelPath(cand.normalizedRelStem);
    const bool curBackup = isBackupAssetRelPath(current.normalizedRelStem);
    if (candBackup != curBackup) {
        return !candBackup;
    }
    const bool candUprez = cand.isUprez();
    const bool curUprez = current.isUprez();
    if (candUprez != curUprez) {
        return candUprez;
    }
    if (candUprez && curUprez) {
        if (cand.dimensions.valid != current.dimensions.valid) {
            return cand.dimensions.valid;
        }
        if (cand.dimensions.valid && current.dimensions.valid) {
            const std::uint64_t candArea =
                static_cast<std::uint64_t>(cand.dimensions.width) *
                static_cast<std::uint64_t>(cand.dimensions.height);
            const std::uint64_t curArea =
                static_cast<std::uint64_t>(current.dimensions.width) *
                static_cast<std::uint64_t>(current.dimensions.height);
            if (candArea != curArea) {
                return candArea > curArea;
            }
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
        const std::string rawFileStem = detail::extractRawFileStemLower(stxOrRelPath);
        const TextureVisualCategory catHint =
            (preferredCategory != TextureVisualCategory::Unknown)
                ? preferredCategory
                : detail::inferCategoryFromRelPath(relStem, baseStem, rawFileStem);

        auto pickBest = [this](const std::vector<std::size_t>& indices,
                               TextureVisualCategory preferredCat) -> const UprezTextureEntry* {
            if (indices.empty()) {
                return nullptr;
            }
            const UprezTextureEntry* best = &entries_[indices[0]];
            for (std::size_t k = 1u; k < indices.size(); ++k) {
                const UprezTextureEntry& cand = entries_[indices[k]];
                if (detail::isBetterUprezCandidate(cand, *best, preferredCat)) {
                    best = &cand;
                }
            }
            return best;
        };

        const UprezTextureEntry* bestUprez = nullptr;
        const UprezTextureEntry* stxFallback = nullptr;

        auto considerCandidate = [&](const UprezTextureEntry* cand,
                                     bool enforceCategoryCompat) noexcept {
            if (cand == nullptr) {
                return;
            }
            const bool categoryCompatible =
                !enforceCategoryCompat ||
                (catHint == TextureVisualCategory::Unknown) ||
                (cand->category == catHint);
            if (cand->isUprez()) {
                if (!categoryCompatible) {
                    return;
                }
                if (bestUprez == nullptr ||
                    detail::isBetterUprezCandidate(*cand, *bestUprez, catHint)) {
                    bestUprez = cand;
                }
            } else {
                if (!categoryCompatible) {
                    return;
                }
                if (stxFallback == nullptr ||
                    detail::isBetterUprezCandidate(*cand, *stxFallback, catHint)) {
                    stxFallback = cand;
                }
            }
        };

        // 1. Exact relative path match.
        //    Keep searching step 2/3 so a higher-resolution same-category uprez image
        //    in another directory (e.g., flat topaz-out-clint/embedded/) or a non-v_
        //    weapon uprez image is never shadowed by a lower-res exact-path file.
        //    Enforce category compatibility when the query is a flat filename (no '/')
        //    or when the caller passed an explicit preferredCategory.
        if (!relStem.empty()) {
            const auto relIt = byRelStem_.find(relStem);
            if (relIt != byRelStem_.end() && !relIt->second.empty()) {
                const bool enforceCat =
                    (relStem.find('/') == std::string::npos) ||
                    (preferredCategory != TextureVisualCategory::Unknown);
                considerCandidate(
                    pickBest(relIt->second, enforceCat ? catHint : TextureVisualCategory::Unknown),
                    enforceCat);
            }
        }

        // 2. Basename stem match (disambiguated by category hint, then area/tier/format).
        if (!baseStem.empty()) {
            const auto baseIt = byBaseStem_.find(baseStem);
            if (baseIt != byBaseStem_.end() && !baseIt->second.empty()) {
                considerCandidate(pickBest(baseIt->second, catHint), true);
            }
            // 3. Viewmodel weapon stem fallback ("v_rifle" -> "rifle", "v_shotgun" -> "shotgun").
            //    Still runs if step 1/2 only found a low-res .stx or lower-res v_ texture.
            if (baseStem.size() > 2u && baseStem[0] == 'v' && baseStem[1] == '_') {
                const std::string weaponStem = baseStem.substr(2u);
                const auto wIt = byBaseStem_.find(weaponStem);
                if (wIt != byBaseStem_.end() && !wIt->second.empty()) {
                    const TextureVisualCategory weaponCatHint =
                        (catHint != TextureVisualCategory::Unknown)
                            ? catHint
                            : resolveTextureVisualRoute(weaponStem).category;
                    const UprezTextureEntry* wBest = pickBest(wIt->second, weaponCatHint);
                    if (wBest != nullptr &&
                        (weaponCatHint == TextureVisualCategory::Unknown ||
                         wBest->category == weaponCatHint)) {
                        considerCandidate(wBest, true);
                    }
                }
            }
        }
        return (bestUprez != nullptr) ? bestUprez : stxFallback;
    }

    // Resolves a live dinosaur skin texture through the uprez index, enforcing
    // TextureVisualCategory::DinoSkin so particle/terrain/weapon stems cannot shadow it.
    [[nodiscard]] const UprezTextureEntry* resolveDinoSkin(
        std::string_view skinStemOrPath) const noexcept {
        const UprezTextureEntry* best = resolve(skinStemOrPath, TextureVisualCategory::DinoSkin);
        const std::string baseStem = detail::normalizeBaseTextureStem(skinStemOrPath);
        auto trySkinAlias = [&](std::string_view alias) noexcept {
            if (alias.empty() || alias == baseStem) {
                return;
            }
            const UprezTextureEntry* cand = resolve(alias, TextureVisualCategory::DinoSkin);
            if (cand != nullptr &&
                (best == nullptr ||
                 detail::isBetterUprezCandidate(*cand, *best, TextureVisualCategory::DinoSkin))) {
                best = cand;
            }
        };
        if (baseStem == "sty_c_a") {
            trySkinAlias("stys_c_a");
        } else if (baseStem == "stys_c_a") {
            trySkinAlias("sty_c_a");
        }
        return best;
    }

    // Resolves a live weapon or first-person viewmodel texture (e.g. "v_rifle",
    // "0273-v_rifle.stx", "v_shotgun", "rifle", weapon class/projectile aliases
    // like "SDWRifle" / "SDWShotgun" / "SDWRail" / "TrankRifleProj" / "ShockRod",
    // or equipment viewmodels/keys like "v_call_box" / "CallBox" / "v_dino_bait" /
    // "DinoBait" / "v_stasis_mine" / "StasisMine" / "v_tsu") enforcing the matching
    // Weapon or Equipment category.
    [[nodiscard]] const UprezTextureEntry* resolveWeaponOrViewmodel(
        std::string_view weaponOrViewmodelStemOrPath) const noexcept {
        TextureVisualCategory cat = TextureVisualCategory::Weapon;
        const std::string baseStem = detail::normalizeBaseTextureStem(weaponOrViewmodelStemOrPath);
        std::string_view lookup = weaponOrViewmodelStemOrPath;
        const bool hasViewmodelPrefix =
            baseStem.size() > 2u && baseStem[0] == 'v' && baseStem[1] == '_';
        const std::string_view unprefixed =
            hasViewmodelPrefix ? std::string_view(baseStem).substr(2u)
                               : std::string_view(baseStem);
        const std::string compact = detail::stripSeparatorsLower(unprefixed);

        const std::string_view canonicalEquipStem =
            detail::canonicalEquipmentStemForCompact(compact);

        if (!canonicalEquipStem.empty()) {
            cat = TextureVisualCategory::Equipment;
            const UprezTextureEntry* direct = resolve(weaponOrViewmodelStemOrPath, cat);
            const UprezTextureEntry* canon = resolve(canonicalEquipStem, cat);
            const UprezTextureEntry* best = direct;
            if (canon != nullptr &&
                (best == nullptr ||
                 detail::isBetterUprezCandidate(*canon, *best, cat))) {
                best = canon;
            }
            if (canonicalEquipStem == "thermal_optics") {
                const UprezTextureEntry* typo = resolve("themal_optics", cat);
                if (typo != nullptr &&
                    (best == nullptr ||
                     detail::isBetterUprezCandidate(*typo, *best, cat))) {
                    best = typo;
                }
            }
            // ThermalOptics uses 0140-thermal.stx (OpticsOverlay) when no dedicated
            // Equipment thermal_optics texture is present in the index.
            if (canonicalEquipStem == "thermal_optics" &&
                (best == nullptr || !best->isUprez())) {
                const UprezTextureEntry* overlay =
                    resolve("thermal", TextureVisualCategory::OpticsOverlay);
                if (overlay != nullptr &&
                    (best == nullptr || overlay->isUprez())) {
                    return overlay;
                }
            }
            return best;
        }

        const TextureVisualCategory baseCat = resolveTextureVisualRoute(baseStem).category;
        const TextureVisualCategory unprefixedCat =
            hasViewmodelPrefix ? resolveTextureVisualRoute(unprefixed).category
                               : TextureVisualCategory::Unknown;
        if (detail::isViewmodelRoutableNonWeaponCategory(baseCat)) {
            cat = baseCat;
        } else if (baseCat == TextureVisualCategory::Unknown &&
                   (baseStem.rfind("crosshair", 0u) == 0u ||
                    (hasViewmodelPrefix && unprefixed.rfind("crosshair", 0u) == 0u))) {
            cat = TextureVisualCategory::CrosshairOverlay;
        } else if (baseCat == TextureVisualCategory::Unknown &&
                   (baseStem.rfind("reticle_", 0u) == 0u ||
                    (hasViewmodelPrefix && unprefixed.rfind("reticle_", 0u) == 0u) ||
                    baseStem.rfind("bar_right_", 0u) == 0u ||
                    (hasViewmodelPrefix && unprefixed.rfind("bar_right_", 0u) == 0u) ||
                    baseStem.rfind("bar_left_", 0u) == 0u ||
                    (hasViewmodelPrefix && unprefixed.rfind("bar_left_", 0u) == 0u) ||
                    baseStem.rfind("icon_", 0u) == 0u ||
                    (hasViewmodelPrefix && unprefixed.rfind("icon_", 0u) == 0u))) {
            cat = TextureVisualCategory::HudOverlay;
        } else if (hasViewmodelPrefix &&
                   detail::isViewmodelRoutableNonWeaponCategory(unprefixedCat)) {
            cat = unprefixedCat;
        } else if (baseCat == TextureVisualCategory::Unknown &&
                   (baseStem == "railgun_projectile" || baseStem == "raillgun_projectile")) {
            cat = TextureVisualCategory::ProjectileFx;
        } else if (baseCat == TextureVisualCategory::Unknown) {
            const std::string relStem =
                detail::normalizeRelativeTextureStem(weaponOrViewmodelStemOrPath);
            if (relStem.find('/') != std::string::npos) {
                const std::string rawFileStem =
                    detail::extractRawFileStemLower(weaponOrViewmodelStemOrPath);
                const TextureVisualCategory folderCat =
                    detail::inferCategoryFromRelPath(relStem, baseStem, rawFileStem);
                if (folderCat != TextureVisualCategory::Unknown) {
                    cat = folderCat;
                }
            }
        }
        const UprezTextureEntry* direct = resolve(lookup, cat);
        if (cat == TextureVisualCategory::Weapon) {
            std::string_view canonicalWeaponStem = resolveWeaponTextureStem(baseStem);
            if (canonicalWeaponStem.empty()) {
                canonicalWeaponStem = resolveWeaponTextureStem(compact);
            }
            if (canonicalWeaponStem.empty() && unprefixed == "raillgun") {
                canonicalWeaponStem = "railgun";
            }
            if (!canonicalWeaponStem.empty() && canonicalWeaponStem != unprefixed) {
                const UprezTextureEntry* canon = resolve(canonicalWeaponStem, cat);
                if (canon != nullptr &&
                    (direct == nullptr ||
                     detail::isBetterUprezCandidate(*canon, *direct, cat))) {
                    direct = canon;
                }
            }
            // Match ISO filename typo "models/weapons/raillgun.jpg" when querying railgun,
            // and space variant "models/weapons/tranquilizer pistol.jpg" when querying tranquilizer_pistol.
            if (canonicalWeaponStem == "railgun" || unprefixed == "railgun") {
                const UprezTextureEntry* typo = resolve("raillgun", cat);
                if (typo != nullptr &&
                    (direct == nullptr ||
                     detail::isBetterUprezCandidate(*typo, *direct, cat))) {
                    direct = typo;
                }
            } else if (canonicalWeaponStem == "tranquilizer_pistol" ||
                       unprefixed == "tranquilizer_pistol" ||
                       unprefixed == "tranquilizer pistol") {
                const std::string_view alt =
                    (unprefixed == "tranquilizer pistol") ? std::string_view("tranquilizer_pistol")
                                                          : std::string_view("tranquilizer pistol");
                const UprezTextureEntry* variant = resolve(alt, cat);
                if (variant != nullptr &&
                    (direct == nullptr ||
                     detail::isBetterUprezCandidate(*variant, *direct, cat))) {
                    direct = variant;
                }
            } else if (canonicalWeaponStem == "tranquilizer_rifle" ||
                       unprefixed == "tranquilizer_rifle" ||
                       unprefixed == "tranquilizer rifle") {
                const std::string_view alt =
                    (unprefixed == "tranquilizer rifle") ? std::string_view("tranquilizer_rifle")
                                                         : std::string_view("tranquilizer rifle");
                const UprezTextureEntry* variant = resolve(alt, cat);
                if (variant != nullptr &&
                    (direct == nullptr ||
                     detail::isBetterUprezCandidate(*variant, *direct, cat))) {
                    direct = variant;
                }
            }
        } else if (cat == TextureVisualCategory::MuzzleFlash) {
            // Match ISO filename typo "models/weapons/flash_tranqulizer.jpg".
            if (baseStem == "flash_tranquilizer") {
                const UprezTextureEntry* typo = resolve("flash_tranqulizer", cat);
                if (typo != nullptr &&
                    (direct == nullptr ||
                     detail::isBetterUprezCandidate(*typo, *direct, cat))) {
                    direct = typo;
                }
            } else if (baseStem == "flash_tranqulizer") {
                const UprezTextureEntry* canon = resolve("flash_tranquilizer", cat);
                if (canon != nullptr &&
                    (direct == nullptr ||
                     detail::isBetterUprezCandidate(*canon, *direct, cat))) {
                    direct = canon;
                }
            }
        } else if (cat == TextureVisualCategory::ProjectileFx) {
            // Match ISO filename typo "models/weapons/raillgun_projectile.jpg".
            if (baseStem == "railgun_projectile") {
                const UprezTextureEntry* typo = resolve("raillgun_projectile", cat);
                if (typo != nullptr &&
                    (direct == nullptr ||
                     detail::isBetterUprezCandidate(*typo, *direct, cat))) {
                    direct = typo;
                }
            } else if (baseStem == "raillgun_projectile") {
                const UprezTextureEntry* canon = resolve("railgun_projectile", cat);
                if (canon != nullptr &&
                    (direct == nullptr ||
                     detail::isBetterUprezCandidate(*canon, *direct, cat))) {
                    direct = canon;
                }
            }
        }
        return direct;
    }

    // Resolves an authentic HUD, crosshair, or TSU map/radar overlay sprite
    // through the uprez index, enforcing its matching overlay category so
    // non-HUD assets sharing a stem cannot shadow it and Clint's full-resolution
    // uprez images always beat low-res .stx fallbacks.
    // Also bridges archive/code stems ("hud_compass", "hud_bar_full", "hud_icon_*")
    // with authentic ISO /Setup/Home/models/weapons/crosshair/ stems ("compass",
    // "bars_full", "icon_*") and selects the highest-priority/resolution match.
    [[nodiscard]] const UprezTextureEntry* resolveHudOverlay(
        std::string_view stemOrRelPath) const noexcept {
        const std::string relStem = detail::normalizeRelativeTextureStem(stemOrRelPath);
        const std::string baseStem = detail::normalizeBaseTextureStem(stemOrRelPath);
        const std::string rawFileStem = detail::extractRawFileStemLower(stemOrRelPath);
        const std::string compact = detail::stripSeparatorsLower(baseStem);
        const std::string_view canonicalEquipStem =
            detail::canonicalEquipmentStemForCompact(compact);
        const bool isThermalOpticsQuery = (canonicalEquipStem == "thermal_optics");
        const bool isHudEquipQuery =
            (!canonicalEquipStem.empty() && !isThermalOpticsQuery);
        TextureVisualCategory cat =
            isThermalOpticsQuery
                ? TextureVisualCategory::OpticsOverlay
                : isHudEquipQuery
                      ? TextureVisualCategory::Equipment
                      : detail::inferCategoryFromRelPath(relStem, baseStem, rawFileStem);
        if (cat != TextureVisualCategory::CrosshairOverlay &&
            cat != TextureVisualCategory::TsuOverlay &&
            cat != TextureVisualCategory::OpticsOverlay &&
            cat != TextureVisualCategory::HudOverlay) {
            if ((baseStem == "tsu" || baseStem == "cover_scent" ||
                 isHudEquipQuery) &&
                cat == TextureVisualCategory::Equipment) {
                // Keep Equipment category so HUD/equipment queries ("tsu",
                // "MappingDevice", "cover_scent", "call_box", "dino_bait",
                // "stasis_mine", "binoculars", "night_vision", "scope" and their
                // class/command aliases) resolve to authentic uprez equipment textures.
            } else if (baseStem == "tsu_beam" &&
                       cat == TextureVisualCategory::EquipmentFx) {
                // Keep EquipmentFx category so hud_layout.cpp's "tsu_beam" HUD query
                // resolves to its authentic uprez beam texture.
            } else {
                cat = (baseStem.rfind("crosshair", 0u) == 0u)
                          ? TextureVisualCategory::CrosshairOverlay
                          : TextureVisualCategory::HudOverlay;
            }
        }
        const UprezTextureEntry* best = resolve(stemOrRelPath, cat);
        auto tryAlias = [&](std::string_view alias) noexcept {
            if (alias.empty() || alias == baseStem) {
                return;
            }
            const UprezTextureEntry* cand = resolve(alias, cat);
            if (cand != nullptr &&
                (best == nullptr || detail::isBetterUprezCandidate(*cand, *best, cat))) {
                best = cand;
            }
        };
        if (cat == TextureVisualCategory::Equipment && isHudEquipQuery) {
            tryAlias(canonicalEquipStem);
            // Fall back to CrosshairOverlay optics reticle textures when no uprez
            // Equipment texture exists for binoculars/scope (symmetric with
            // crosshair_binoculars/crosshair_scope -> Equipment).
            if ((canonicalEquipStem == "binoculars" || canonicalEquipStem == "scope") &&
                (best == nullptr || !best->isUprez())) {
                const std::string_view crosshairStem =
                    (canonicalEquipStem == "binoculars") ? "crosshair_binoculars"
                                                         : "crosshair_scope";
                const UprezTextureEntry* cand =
                    resolve(crosshairStem, TextureVisualCategory::CrosshairOverlay);
                if (cand != nullptr &&
                    (best == nullptr || (!best->isUprez() && cand->isUprez()) ||
                     detail::isBetterUprezCandidate(*cand, *best, cat))) {
                    best = cand;
                }
            } else if (canonicalEquipStem == "night_vision" &&
                       (best == nullptr || !best->isUprez())) {
                const UprezTextureEntry* cand =
                    resolve("night_vision_overlay", TextureVisualCategory::OpticsOverlay);
                if (cand != nullptr &&
                    (best == nullptr || (!best->isUprez() && cand->isUprez()) ||
                     detail::isBetterUprezCandidate(*cand, *best, cat))) {
                    best = cand;
                }
            }
        } else if (cat == TextureVisualCategory::OpticsOverlay &&
                   baseStem == "night_vision_overlay" &&
                   (best == nullptr || !best->isUprez())) {
            const UprezTextureEntry* cand =
                resolve("night_vision", TextureVisualCategory::Equipment);
            if (cand != nullptr &&
                (best == nullptr || (!best->isUprez() && cand->isUprez()) ||
                 detail::isBetterUprezCandidate(*cand, *best, cat))) {
                best = cand;
            }
        } else if (cat == TextureVisualCategory::OpticsOverlay && isThermalOpticsQuery) {
            tryAlias("thermal");
            tryAlias("thermal_optics");
            tryAlias("themal_optics");
            // Fall back to Equipment category (e.g. models/equipment/themal_optics.png)
            // when no uprez OpticsOverlay texture exists.
            if (best == nullptr || !best->isUprez()) {
                auto tryEquipFallback = [&](std::string_view alias) noexcept {
                    const UprezTextureEntry* cand =
                        resolve(alias, TextureVisualCategory::Equipment);
                    if (cand != nullptr &&
                        (best == nullptr || (!best->isUprez() && cand->isUprez()) ||
                         detail::isBetterUprezCandidate(*cand, *best, cat))) {
                        best = cand;
                    }
                };
                tryEquipFallback("thermal_optics");
                tryEquipFallback("themal_optics");
                tryEquipFallback("thermal");
            }
        } else if (cat == TextureVisualCategory::CrosshairOverlay) {
            // Bridge hud_layout.cpp reticle stems with authentic ISO
            // /Setup/Home/models/weapons/crosshair/ color and alpha mask textures
            // (never aliasing RGB queries to grayscale *_a alpha masks).
            if (baseStem == "crosshair_reticle_green") {
                tryAlias("crosshair_green");
            } else if (baseStem == "crosshair_green") {
                tryAlias("crosshair_reticle_green");
            } else if (baseStem == "crosshair_reticle_red") {
                tryAlias("crosshair_red");
            } else if (baseStem == "crosshair_red") {
                tryAlias("crosshair_reticle_red");
            } else if (baseStem == "crosshair_reticle_cross") {
                tryAlias("crosshair_cross");
            } else if (baseStem == "crosshair_cross") {
                tryAlias("crosshair_reticle_cross");
            } else if (baseStem == "crosshair_reticle_cross_a") {
                tryAlias("crosshair_cross_a");
            } else if (baseStem == "crosshair_cross_a") {
                tryAlias("crosshair_reticle_cross_a");
            } else if (baseStem == "crosshair_indicator_ring") {
                tryAlias("crosshair_indicator");
            } else if (baseStem == "crosshair_indicator") {
                tryAlias("crosshair_indicator_ring");
            } else if (baseStem == "crosshair_green_a" ||
                       baseStem == "crosshair_red_a" ||
                       baseStem == "crosshair_reticle_green_a" ||
                       baseStem == "crosshair_reticle_red_a") {
                tryAlias("crosshair_a");
            } else if (baseStem == "crosshair_a") {
                tryAlias("crosshair_green_a");
                tryAlias("crosshair_red_a");
                tryAlias("crosshair_reticle_green_a");
                tryAlias("crosshair_reticle_red_a");
            } else if ((baseStem == "crosshair_binoculars" || baseStem == "crosshair_scope") &&
                       (best == nullptr || !best->isUprez())) {
                const std::string_view equipStem =
                    (baseStem == "crosshair_binoculars") ? "binoculars" : "scope";
                const UprezTextureEntry* cand =
                    resolve(equipStem, TextureVisualCategory::Equipment);
                if (cand != nullptr &&
                    (best == nullptr || (!best->isUprez() && cand->isUprez()) ||
                     detail::isBetterUprezCandidate(*cand, *best, cat))) {
                    best = cand;
                }
            }
            if (best == nullptr || !best->isUprez()) {
                std::string_view hudReticleStem;
                if (baseStem == "crosshair_green" || baseStem == "crosshair_reticle_green") {
                    hudReticleStem = "reticle_green";
                } else if (baseStem == "crosshair_red" || baseStem == "crosshair_reticle_red") {
                    hudReticleStem = "reticle_red";
                } else if (baseStem == "crosshair_cross" || baseStem == "crosshair_reticle_cross") {
                    hudReticleStem = "reticle_cross";
                } else if (baseStem == "crosshair_dot" || baseStem == "crosshair_reticle_dot") {
                    hudReticleStem = "reticle_dot";
                }
                if (!hudReticleStem.empty()) {
                    const UprezTextureEntry* cand =
                        resolve(hudReticleStem, TextureVisualCategory::HudOverlay);
                    if (cand != nullptr &&
                        (best == nullptr || (!best->isUprez() && cand->isUprez()) ||
                         detail::isBetterUprezCandidate(*cand, *best, cat))) {
                        best = cand;
                    }
                }
            }
        } else if (cat == TextureVisualCategory::HudOverlay) {
            if (baseStem == "hud_compass") {
                tryAlias("compass");
            } else if (baseStem == "compass") {
                tryAlias("hud_compass");
            } else if (baseStem == "hud_compass_a") {
                tryAlias("compass_a");
            } else if (baseStem == "compass_a") {
                tryAlias("hud_compass_a");
            } else if (baseStem == "hud_compass_ring") {
                tryAlias("compass_ring");
            } else if (baseStem == "compass_ring") {
                tryAlias("hud_compass_ring");
            } else if (baseStem == "hud_compass_indicators") {
                tryAlias("compass_indicators");
            } else if (baseStem == "compass_indicators") {
                tryAlias("hud_compass_indicators");
            } else if (baseStem == "hud_bar_a" || baseStem == "hud_bars_a") {
                tryAlias("bars_a");
                tryAlias("bar_a");
                tryAlias(baseStem == "hud_bar_a" ? "hud_bars_a" : "hud_bar_a");
            } else if (baseStem == "bars_a" || baseStem == "bar_a") {
                tryAlias("hud_bar_a");
                tryAlias("hud_bars_a");
                tryAlias(baseStem == "bars_a" ? "bar_a" : "bars_a");
            } else if (baseStem == "hud_bar_outline" || baseStem == "hud_bars_outline") {
                tryAlias("bar_outline");
                tryAlias("bars_outline");
                tryAlias(baseStem == "hud_bar_outline" ? "hud_bars_outline" : "hud_bar_outline");
            } else if (baseStem == "bar_outline" || baseStem == "bars_outline") {
                tryAlias("hud_bar_outline");
                tryAlias("hud_bars_outline");
                tryAlias(baseStem == "bar_outline" ? "bars_outline" : "bar_outline");
            } else if (baseStem == "hud_bar_empty" || baseStem == "hud_bars_empty" ||
                       baseStem == "hud_bar_back" || baseStem == "hud_bars_back") {
                tryAlias("bars_empty");
                tryAlias("bar_empty");
                if (baseStem == "hud_bar_empty") {
                    tryAlias("hud_bars_empty");
                } else if (baseStem == "hud_bars_empty") {
                    tryAlias("hud_bar_empty");
                } else if (baseStem == "hud_bar_back") {
                    tryAlias("hud_bars_back");
                    tryAlias("hud_bar_empty");
                    tryAlias("hud_bars_empty");
                } else {
                    tryAlias("hud_bar_back");
                    tryAlias("hud_bar_empty");
                    tryAlias("hud_bars_empty");
                }
            } else if (baseStem == "bars_empty" || baseStem == "bar_empty") {
                tryAlias("hud_bar_empty");
                tryAlias("hud_bars_empty");
                tryAlias("hud_bar_back");
                tryAlias("hud_bars_back");
                tryAlias(baseStem == "bars_empty" ? "bar_empty" : "bars_empty");
            } else if (baseStem == "hud_bar_full" || baseStem == "hud_bars_full" ||
                       baseStem == "hud_bar_fill" || baseStem == "hud_bars_fill") {
                tryAlias("bars_full");
                tryAlias("bar_full");
                if (baseStem == "hud_bar_full") {
                    tryAlias("hud_bars_full");
                } else if (baseStem == "hud_bars_full") {
                    tryAlias("hud_bar_full");
                } else if (baseStem == "hud_bar_fill") {
                    tryAlias("hud_bars_fill");
                    tryAlias("hud_bar_full");
                    tryAlias("hud_bars_full");
                } else {
                    tryAlias("hud_bar_fill");
                    tryAlias("hud_bar_full");
                    tryAlias("hud_bars_full");
                }
            } else if (baseStem == "bars_full" || baseStem == "bar_full") {
                tryAlias("hud_bar_full");
                tryAlias("hud_bars_full");
                tryAlias("hud_bar_fill");
                tryAlias("hud_bars_fill");
                tryAlias(baseStem == "bars_full" ? "bar_full" : "bars_full");
            } else if (baseStem == "hud_bar_solid_a" || baseStem == "hud_bars_solid_a") {
                tryAlias("bars_solid_a");
                tryAlias("bar_solid_a");
                tryAlias(baseStem == "hud_bar_solid_a" ? "hud_bars_solid_a" : "hud_bar_solid_a");
            } else if (baseStem == "bars_solid_a" || baseStem == "bar_solid_a") {
                tryAlias("hud_bar_solid_a");
                tryAlias("hud_bars_solid_a");
                tryAlias(baseStem == "bars_solid_a" ? "bar_solid_a" : "bars_solid_a");
            } else if (baseStem == "hud_bar_solid_full" || baseStem == "hud_bars_solid_full") {
                tryAlias("bars_solid_full");
                tryAlias("bar_solid_full");
                tryAlias(baseStem == "hud_bar_solid_full" ? "hud_bars_solid_full" : "hud_bar_solid_full");
            } else if (baseStem == "bars_solid_full" || baseStem == "bar_solid_full") {
                tryAlias("hud_bar_solid_full");
                tryAlias("hud_bars_solid_full");
                tryAlias(baseStem == "bars_solid_full" ? "bar_solid_full" : "bars_solid_full");
            } else if (baseStem == "hud_bar_unavailable" || baseStem == "hud_bars_unavailable") {
                tryAlias("bars_unavailable");
                tryAlias("bar_unavailable");
                tryAlias(baseStem == "hud_bar_unavailable" ? "hud_bars_unavailable" : "hud_bar_unavailable");
            } else if (baseStem == "bars_unavailable" || baseStem == "bar_unavailable") {
                tryAlias("hud_bar_unavailable");
                tryAlias("hud_bars_unavailable");
                tryAlias(baseStem == "bars_unavailable" ? "bar_unavailable" : "bars_unavailable");
            } else if (baseStem == "hud_bar_solid_unavailable" ||
                       baseStem == "hud_bars_solid_unavailable") {
                tryAlias("bars_solid_unavailable");
                tryAlias("bar_solid_unavailable");
                tryAlias(baseStem == "hud_bar_solid_unavailable" ? "hud_bars_solid_unavailable"
                                                                 : "hud_bar_solid_unavailable");
            } else if (baseStem == "bars_solid_unavailable" ||
                       baseStem == "bar_solid_unavailable") {
                tryAlias("hud_bar_solid_unavailable");
                tryAlias("hud_bars_solid_unavailable");
                tryAlias(baseStem == "bars_solid_unavailable" ? "bar_solid_unavailable"
                                                              : "bars_solid_unavailable");
            } else if (baseStem == "hud_bar_solid_empty" || baseStem == "hud_bars_solid_empty") {
                tryAlias("bar_solid_empty");
                tryAlias("bars_solid_empty");
                tryAlias(baseStem == "hud_bar_solid_empty" ? "hud_bars_solid_empty"
                                                           : "hud_bar_solid_empty");
            } else if (baseStem == "bar_solid_empty" || baseStem == "bars_solid_empty") {
                tryAlias("hud_bar_solid_empty");
                tryAlias("hud_bars_solid_empty");
                tryAlias(baseStem == "bars_solid_empty" ? "bar_solid_empty" : "bars_solid_empty");
            } else if (baseStem.rfind("hud_icon_", 0u) == 0u) {
                tryAlias(std::string_view(baseStem).substr(4u)); // "icon_*"
            } else if (baseStem.rfind("icon_", 0u) == 0u) {
                tryAlias("hud_" + baseStem); // "hud_icon_*"
            } else if ((baseStem == "reticle_green" || baseStem == "reticle_red" ||
                        baseStem == "reticle_cross" || baseStem == "reticle_dot") &&
                       (best == nullptr || !best->isUprez())) {
                auto tryCrosshairFallback = [&](std::string_view alias) noexcept {
                    const UprezTextureEntry* cand =
                        resolve(alias, TextureVisualCategory::CrosshairOverlay);
                    if (cand != nullptr &&
                        (best == nullptr || (!best->isUprez() && cand->isUprez()) ||
                         detail::isBetterUprezCandidate(*cand, *best, cat))) {
                        best = cand;
                    }
                };
                if (baseStem == "reticle_green") {
                    tryCrosshairFallback("crosshair_green");
                    tryCrosshairFallback("crosshair_reticle_green");
                } else if (baseStem == "reticle_red") {
                    tryCrosshairFallback("crosshair_red");
                    tryCrosshairFallback("crosshair_reticle_red");
                } else if (baseStem == "reticle_cross") {
                    tryCrosshairFallback("crosshair_cross");
                    tryCrosshairFallback("crosshair_reticle_cross");
                } else {
                    tryCrosshairFallback("crosshair_dot");
                    tryCrosshairFallback("crosshair_reticle_dot");
                }
            }
        }
        return best;
    }

    // Resolves authentic 2D menu/interface art (e.g. Trophy Room "trophy_bg",
    // Choose Mission "random.JPG" / "e1_m1.JPG", Options/Pause/Quit screens,
    // Choose Equipment weapon pictures) through the uprez index.
    // Prefers files under 2d/ / interface/ / menus/ / 2d art/interface/ and
    // rejects unrelated world categories (particles, terrain, flora, skyboxes,
    // decals, water, dino skins) so world textures can never shadow menu art.
    // Within eligible candidates, always selects Clint's highest-resolution
    // uprez image over low-res originals or .stx fallbacks.
    [[nodiscard]] const UprezTextureEntry* resolveMenuArt(
        std::string_view stemOrRelPath) const noexcept {
        if (stemOrRelPath.empty() || entries_.empty()) {
            return nullptr;
        }
        const std::string relStem = detail::normalizeRelativeTextureStem(stemOrRelPath);
        const std::string baseStem = detail::normalizeBaseTextureStem(stemOrRelPath);
        if (relStem.empty() && baseStem.empty()) {
            return nullptr;
        }

        auto isEligibleMenuCandidate = [](const UprezTextureEntry& e) noexcept {
            if (detail::isMenuOrInterfaceRelPath(e.normalizedRelStem)) {
                return true;
            }
            return e.category == TextureVisualCategory::Unknown ||
                   e.category == TextureVisualCategory::HudOverlay ||
                   e.category == TextureVisualCategory::OpticsOverlay ||
                   e.category == TextureVisualCategory::Weapon ||
                   e.category == TextureVisualCategory::Equipment;
        };

        auto isBetterMenuCandidate = [](const UprezTextureEntry& cand,
                                        const UprezTextureEntry& current) noexcept {
            const bool candMenuDir = detail::isMenuOrInterfaceRelPath(cand.normalizedRelStem);
            const bool curMenuDir = detail::isMenuOrInterfaceRelPath(current.normalizedRelStem);
            const bool candModelAsset =
                !candMenuDir && (cand.category == TextureVisualCategory::Weapon ||
                                 cand.category == TextureVisualCategory::Equipment ||
                                 cand.category == TextureVisualCategory::OpticsOverlay);
            const bool curModelAsset =
                !curMenuDir && (current.category == TextureVisualCategory::Weapon ||
                                current.category == TextureVisualCategory::Equipment ||
                                current.category == TextureVisualCategory::OpticsOverlay);
            if (candModelAsset != curModelAsset) {
                return !candModelAsset;
            }
            if (candMenuDir != curMenuDir) {
                const bool candUprez = cand.isUprez();
                const bool curUprez = current.isUprez();
                if (candUprez != curUprez) {
                    return candUprez;
                }
                if (candUprez && curUprez) {
                    const std::uint64_t candArea =
                        cand.dimensions.valid
                            ? static_cast<std::uint64_t>(cand.dimensions.width) *
                                  static_cast<std::uint64_t>(cand.dimensions.height)
                            : 0u;
                    const std::uint64_t curArea =
                        current.dimensions.valid
                            ? static_cast<std::uint64_t>(current.dimensions.width) *
                                  static_cast<std::uint64_t>(current.dimensions.height)
                            : 0u;
                    if (candArea != curArea) {
                        return candArea > curArea;
                    }
                    if (cand.tier != current.tier) {
                        return static_cast<std::uint8_t>(cand.tier) >
                               static_cast<std::uint8_t>(current.tier);
                    }
                }
                return candMenuDir;
            }
            return detail::isBetterUprezCandidate(cand, current, TextureVisualCategory::Unknown);
        };

        const UprezTextureEntry* best = nullptr;
        auto consider = [&](const UprezTextureEntry& cand) noexcept {
            if (!isEligibleMenuCandidate(cand)) {
                return;
            }
            if (best == nullptr || isBetterMenuCandidate(cand, *best)) {
                best = &cand;
            }
        };

        if (!relStem.empty()) {
            const auto relIt = byRelStem_.find(relStem);
            if (relIt != byRelStem_.end()) {
                for (std::size_t idx : relIt->second) {
                    consider(entries_[idx]);
                }
            }
        }
        if (!baseStem.empty()) {
            const auto baseIt = byBaseStem_.find(baseStem);
            if (baseIt != byBaseStem_.end()) {
                for (std::size_t idx : baseIt->second) {
                    consider(entries_[idx]);
                }
            }
            auto considerByBaseStem = [&](std::string_view stem) noexcept {
                if (stem.empty() || stem == baseStem) {
                    return;
                }
                const auto sIt = byBaseStem_.find(std::string(stem));
                if (sIt != byBaseStem_.end()) {
                    for (std::size_t idx : sIt->second) {
                        consider(entries_[idx]);
                    }
                }
            };
            // Viewmodel prefix fallback for Choose Equipment weapon/item pictures
            // (e.g. "v_rifle" -> "rifle", "v_call_box" -> "call_box").
            const bool hasViewmodelPrefix =
                baseStem.size() > 2u && baseStem[0] == 'v' && baseStem[1] == '_';
            const std::string_view unprefixed =
                hasViewmodelPrefix ? std::string_view(baseStem).substr(2u)
                                   : std::string_view(baseStem);
            if (hasViewmodelPrefix) {
                considerByBaseStem(unprefixed);
            }
            // Canonical weapon/equipment class aliases and ISO typo fallback
            // (e.g. "SDWRail" / "v_railgun" -> "railgun" / "raillgun",
            // "CallBox" -> "call_box", "MappingDevice" -> "tsu").
            const std::string compact = detail::stripSeparatorsLower(unprefixed);
            const std::string_view canonicalEquipStem =
                detail::canonicalEquipmentStemForCompact(compact);
            if (!canonicalEquipStem.empty()) {
                considerByBaseStem(canonicalEquipStem);
                if (canonicalEquipStem == "thermal_optics") {
                    considerByBaseStem("themal_optics");
                    considerByBaseStem("thermal");
                }
            }
            std::string_view canonicalWeaponStem = resolveWeaponTextureStem(baseStem);
            if (canonicalWeaponStem.empty()) {
                canonicalWeaponStem = resolveWeaponTextureStem(compact);
            }
            if (canonicalWeaponStem.empty() && unprefixed == "raillgun") {
                canonicalWeaponStem = "railgun";
            }
            if (!canonicalWeaponStem.empty()) {
                considerByBaseStem(canonicalWeaponStem);
                if (canonicalWeaponStem == "railgun") {
                    considerByBaseStem("raillgun");
                } else if (canonicalWeaponStem == "tranquilizer_pistol") {
                    considerByBaseStem("tranquilizer pistol");
                } else if (canonicalWeaponStem == "tranquilizer_rifle") {
                    considerByBaseStem("tranquilizer rifle");
                }
            }
            // Bridge ISO Dinopedia portrait name variants/spellings.
            if (baseStem == "utahraptor") {
                considerByBaseStem("utah");
            } else if (baseStem == "utah") {
                considerByBaseStem("utahraptor");
            } else if (baseStem == "iguanodon") {
                considerByBaseStem("iguanadon");
            } else if (baseStem == "iguanadon") {
                considerByBaseStem("iguanodon");
            } else if (baseStem == "styracosaurus") {
                considerByBaseStem("styrachosaurus");
            } else if (baseStem == "styrachosaurus") {
                considerByBaseStem("styracosaurus");
            } else if (baseStem == "t_rex") {
                considerByBaseStem("trex");
            } else if (baseStem == "trex") {
                considerByBaseStem("t_rex");
            }
        }
        return best;
    }

    // Resolves a live world/terrain/water/skybox/flora texture with an optional
    // category hint (defaults to folder-aware + archive-prefix-aware inference
    // so relative paths like "2D Art/Particles/Dirt.stx" keep their category).
    [[nodiscard]] const UprezTextureEntry* resolveWorldTexture(
        std::string_view stemOrRelPath,
        TextureVisualCategory preferredCategory = TextureVisualCategory::Unknown) const noexcept {
        TextureVisualCategory cat = preferredCategory;
        const std::string relStem = detail::normalizeRelativeTextureStem(stemOrRelPath);
        const std::string baseStem = detail::normalizeBaseTextureStem(stemOrRelPath);
        if (cat == TextureVisualCategory::Unknown) {
            const std::string rawFileStem = detail::extractRawFileStemLower(stemOrRelPath);
            cat = detail::inferCategoryFromRelPath(relStem, baseStem, rawFileStem);
        }
        const UprezTextureEntry* best = resolve(stemOrRelPath, cat);
        auto tryWorldAlias = [&](std::string_view alias) noexcept {
            if (alias.empty() || alias == baseStem) {
                return;
            }
            const UprezTextureEntry* cand = resolve(alias, cat);
            if (cand != nullptr &&
                (best == nullptr || detail::isBetterUprezCandidate(*cand, *best, cat))) {
                best = cand;
            }
        };
        if (baseStem == "igneous_rock") {
            tryWorldAlias("igneous rock");
        } else if (baseStem == "igneous rock") {
            tryWorldAlias("igneous_rock");
        } else if (baseStem == "igneous_rock2") {
            tryWorldAlias("igneous rock2");
        } else if (baseStem == "igneous rock2") {
            tryWorldAlias("igneous_rock2");
        } else if (baseStem == "kiosk_pedastal" || baseStem == "kiosk pedastal" ||
                   baseStem == "kiosk_pedestal" || baseStem == "kiosk pedestal") {
            tryWorldAlias("kiosk_pedestal");
            tryWorldAlias("kiosk_pedastal");
            tryWorldAlias("kiosk pedestal");
            tryWorldAlias("kiosk pedastal");
        } else if (baseStem == "kiosk_screen") {
            tryWorldAlias("kiosk screen");
        } else if (baseStem == "kiosk screen") {
            tryWorldAlias("kiosk_screen");
        } else if (baseStem == "fallen_log") {
            tryWorldAlias("fallen log");
        } else if (baseStem == "fallen log") {
            tryWorldAlias("fallen_log");
        } else if (baseStem == "haystack_rock") {
            tryWorldAlias("haystack rock");
        } else if (baseStem == "haystack rock") {
            tryWorldAlias("haystack_rock");
        } else if (baseStem == "haystack_rock_arch") {
            tryWorldAlias("haystack rock arch");
        } else if (baseStem == "haystack rock arch") {
            tryWorldAlias("haystack_rock_arch");
        } else if (baseStem == "skeletal_remains") {
            tryWorldAlias("skeletal remains");
        } else if (baseStem == "skeletal remains") {
            tryWorldAlias("skeletal_remains");
        } else if (baseStem == "skeletal_remains_mask") {
            tryWorldAlias("skeletal remains mask");
        } else if (baseStem == "skeletal remains mask") {
            tryWorldAlias("skeletal_remains_mask");
        } else if (baseStem == "pedistal") {
            tryWorldAlias("pedestal");
        } else if (baseStem == "pedestal") {
            tryWorldAlias("pedistal");
        } else if (baseStem == "eggs") {
            tryWorldAlias("egg");
        } else if (baseStem == "egg") {
            tryWorldAlias("eggs");
        } else if (baseStem == "bullet_hole_ground") {
            tryWorldAlias("bullet hole ground");
        } else if (baseStem == "bullet hole ground") {
            tryWorldAlias("bullet_hole_ground");
        } else if (baseStem == "bullet_hole_ground_mask") {
            tryWorldAlias("bullet hole ground_mask");
        } else if (baseStem == "bullet hole ground_mask") {
            tryWorldAlias("bullet_hole_ground_mask");
        } else if (baseStem == "bullet_hole_general") {
            tryWorldAlias("bullet hole general");
        } else if (baseStem == "bullet hole general") {
            tryWorldAlias("bullet_hole_general");
        } else if (baseStem == "iguanodon_eggs") {
            tryWorldAlias("iguanadon_eggs");
        } else if (baseStem == "iguanadon_eggs") {
            tryWorldAlias("iguanodon_eggs");
        } else if (baseStem == "styracosaurus_eggs") {
            tryWorldAlias("styrachosaurus_eggs");
        } else if (baseStem == "styrachosaurus_eggs") {
            tryWorldAlias("styracosaurus_eggs");
        } else if (baseStem == "footprint_iguanodon") {
            tryWorldAlias("footprint_iguanadon");
        } else if (baseStem == "footprint_iguanadon") {
            tryWorldAlias("footprint_iguanodon");
        } else if (baseStem == "footprint_iguanodon_a") {
            tryWorldAlias("footprint_iguanadon_a");
        } else if (baseStem == "footprint_iguanadon_a") {
            tryWorldAlias("footprint_iguanodon_a");
        } else if (baseStem == "footprint_styracosaurus") {
            tryWorldAlias("footprint_styrachosaurus");
        } else if (baseStem == "footprint_styrachosaurus") {
            tryWorldAlias("footprint_styracosaurus");
        } else if (baseStem == "footprint_styracosaurus_a") {
            tryWorldAlias("footprint_styrachosaurus_a");
        } else if (baseStem == "footprint_styrachosaurus_a") {
            tryWorldAlias("footprint_styracosaurus_a");
        } else if (baseStem == "footprint_t_rex") {
            tryWorldAlias("footprint_trex");
        } else if (baseStem == "footprint_trex") {
            tryWorldAlias("footprint_t_rex");
        } else if (baseStem == "footprint_t_rex_a") {
            tryWorldAlias("footprint_trex_a");
        } else if (baseStem == "footprint_trex_a") {
            tryWorldAlias("footprint_t_rex_a");
        } else if (baseStem == "footprint_utah") {
            tryWorldAlias("footprint_utahraptor");
            tryWorldAlias("footprint_raptor");
        } else if (baseStem == "footprint_utahraptor") {
            tryWorldAlias("footprint_utah");
            tryWorldAlias("footprint_raptor");
        } else if (baseStem == "footprint_raptor") {
            tryWorldAlias("footprint_utahraptor");
            tryWorldAlias("footprint_utah");
        } else if (baseStem == "footprint_utah_a") {
            tryWorldAlias("footprint_utahraptor_a");
            tryWorldAlias("footprint_raptor_a");
        } else if (baseStem == "footprint_utahraptor_a") {
            tryWorldAlias("footprint_utah_a");
            tryWorldAlias("footprint_raptor_a");
        } else if (baseStem == "footprint_raptor_a") {
            tryWorldAlias("footprint_utahraptor_a");
            tryWorldAlias("footprint_utah_a");
        } else if (baseStem == "lily_pad") {
            tryWorldAlias("lilly_pad");
        } else if (baseStem == "lilly_pad") {
            tryWorldAlias("lily_pad");
        } else if (baseStem == "lily_pad_alpha") {
            tryWorldAlias("lilly_pad_alpha");
        } else if (baseStem == "lilly_pad_alpha") {
            tryWorldAlias("lily_pad_alpha");
        } else if (baseStem == "lily_blossom") {
            tryWorldAlias("lilly_blossom");
        } else if (baseStem == "lilly_blossom") {
            tryWorldAlias("lily_blossom");
        } else if (baseStem == "lily_blossom_alpha") {
            tryWorldAlias("lilly_blossom_alpha");
        } else if (baseStem == "lilly_blossom_alpha") {
            tryWorldAlias("lily_blossom_alpha");
        } else if (baseStem == "time_portal") {
            tryWorldAlias("time portal");
        } else if (baseStem == "time portal") {
            tryWorldAlias("time_portal");
        } else if (baseStem.rfind("trophy_sign_", 0u) == 0u ||
                   baseStem.rfind("sign_", 0u) == 0u) {
            const std::string_view signStem = resolveTrophySignTextureStem(baseStem);
            if (!signStem.empty()) {
                tryWorldAlias(signStem);
            }
        } else if (cat == TextureVisualCategory::SkyboxFace &&
                   (best == nullptr || !best->isUprez())) {
            // ISO skyboxes ship shared side faces (*_side.jpg) alongside
            // per-face *.stx files (notably night_* and night2_* which have
            // no per-face .jpg). Prefer an exact per-face uprez if present;
            // only fall back to <prefix>_side when the exact match is absent
            // or still an embedded .stx fallback.
            for (const std::string_view sideSuffix :
                 {std::string_view{"_front"}, std::string_view{"_back"},
                  std::string_view{"_left"}, std::string_view{"_right"}}) {
                if (baseStem.size() > sideSuffix.size() &&
                    baseStem.compare(baseStem.size() - sideSuffix.size(),
                                     sideSuffix.size(), sideSuffix) == 0) {
                    std::string sideAlias =
                        baseStem.substr(0u, baseStem.size() - sideSuffix.size());
                    sideAlias += "_side";
                    tryWorldAlias(sideAlias);
                    break;
                }
            }
        }
        return best;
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
            const std::string rawFileStem = detail::extractRawFileStemLower(relStr);
            entry.category = detail::inferCategoryFromRelPath(normRelStem, normBaseStem, rawFileStem);
            if (entry.isUprez()) {
                entry.dimensions = readUprezImageDimensions(entry.path);
            }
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
