#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace pp {

// Standalone five-face skybox direction, UV, naming, and quad geometry helpers
// for the existing D3D11 left-handed renderer (Native/renderer/d3d11.hpp,
// Native/core/camera.hpp, Native/core/free_fly.hpp).
//
// Verified Primal Prey 1.0.0.1 stock skybox facts (Docs/native/RENDER-SPEC.md,
// Native/core/stock_fog.hpp, verify-1215/{2165,2168,2170,2172}-x64-trace.out):
//   - Five faces only (no _bottom face), loaded in exact suffix order from
//     0x5FEC8C..0x5FECB3: "_front", "_left", "_back", "_right", "_top".
//   - Eight stock SkyTextures sets in Dino.cat (40 STX faces total, all with
//     TXT-RSFog="No"): day, dawn, dusk, night, day2, dawn2, dusk2, night2.
//   - Zone tags MapBackground00..04 store "<stem>.stx"; 0x004F8D0A strips the
//     4-character extension before appending each of the 5 face suffixes.
//   - SkyHelper_50BCD0 (0x0050BCD0..0x0050C439) draws a camera-centered cube
//     scaled by far / 2 in face-index order {4, 0, 3, 2, 1}
//     (Top, Front, Right, Back, Left) using inset UVs [0.0f, 0.999f] (0x3F7FBE77).
//
// Explicit native D3D11 left-handed convention (independent of unverified
// 1.0.0.1 world-axis sign table 0x0050BD00..0x0050BEAB not present in local traces):
//   - World / view axes: +X right, +Y up, +Z forward (D3DLeftHandedZeroToOne).
//   - Face outward normals:
//       Front = +Z, Right = +X, Back = -Z, Left = -X, Top = +Y.
//   - Texture UV axes match standard D3D11 cubemap faces (+Z/-X/-Z/+X/+Y) with
//     top-down image rows (u: 0 left -> 1 right, v: 0 top -> 1 bottom as viewed
//     from inside the cube):
//       Front (+Z): uAxis = +X, vAxis = -Y
//       Right (+X): uAxis = -Z, vAxis = -Y
//       Back  (-Z): uAxis = -X, vAxis = -Y
//       Left  (-X): uAxis = +Z, vAxis = -Y
//       Top   (+Y): uAxis = +X, vAxis = +Z
//   - All 5 faces satisfy cross(uAxis, -vAxis) == outward and stitch continuously
//     across all 4 vertical seams and all 4 upper seams with inward-facing CW
//     triangle winding (D3D11 frontCounterClockwise = false).

inline constexpr std::size_t kSkyFaceCount = 5u;

// Enum values match the exact 0x5FEC8C..0x5FECB3 / pp::kStockSkyboxFaceSuffixes order.
enum class SkyFace : std::uint8_t {
    Front = 0u, // "_front" (+Z)
    Left = 1u,  // "_left"  (-X)
    Back = 2u,  // "_back"  (-Z)
    Right = 3u, // "_right" (+X)
    Top = 4u,   // "_top"   (+Y)
};

// Exact load order from 0x004F8C8E..0x004F8F4D (indices 0..4).
inline constexpr std::array<SkyFace, kSkyFaceCount> kStockSkyLoadOrder{{
    SkyFace::Front,
    SkyFace::Left,
    SkyFace::Back,
    SkyFace::Right,
    SkyFace::Top,
}};

// Exact draw-loop order from SkyHelper_50BCD0 (0x0050BCE4..0x0050BCFC: 4, 0, 3, 2, 1).
inline constexpr std::array<SkyFace, kSkyFaceCount> kStockSkyDrawOrder{{
    SkyFace::Top,
    SkyFace::Front,
    SkyFace::Right,
    SkyFace::Back,
    SkyFace::Left,
}};

inline constexpr std::array<std::string_view, kSkyFaceCount> kSkyFaceSuffixes{{
    "_front",
    "_left",
    "_back",
    "_right",
    "_top",
}};

inline constexpr std::array<std::string_view, kSkyFaceCount> kSkyFaceNames{{
    "front",
    "left",
    "back",
    "right",
    "top",
}};

inline constexpr std::array<std::string_view, 8u> kStockSkyboxStems{{
    "day",
    "dawn",
    "dusk",
    "night",
    "day2",
    "dawn2",
    "dusk2",
    "night2",
}};

enum class SkyBottomPolicy : std::uint8_t {
    // Strict open-bottom 5-face cube: rays exiting the missing -Y face
    // (y < 0 and -y > max(|x|, |z|)) return valid = false with hitOpenBottom = true.
    RejectOpenBottom = 0u,
    // Projects open-bottom rays horizontally onto the dominant side face at
    // v = uvBounds.maxUv (exact nadir (0, -y, 0) deterministically uses Front
    // at u = midUv, v = maxUv), setting valid = true, hitOpenBottom = true,
    // and clampedToBottomEdge = true.
    ClampToSideBottomEdge = 1u,
};

struct SkyVec3 {
    float x = 0.f;
    float y = 0.f;
    float z = 0.f;
};

struct SkyUv {
    float u = 0.f;
    float v = 0.f;
};

struct SkyUvBounds {
    float minUv = 0.f;
    float maxUv = 1.f;
};

inline constexpr SkyUvBounds kSkyUvUnit{0.f, 1.f};
inline constexpr SkyUvBounds kStockSkyUvInset{0.f, 0.999f}; // 0x3F7FBE77 in SkyHelper_50BCD0

struct SkyFaceBasis {
    SkyFace face = SkyFace::Front;
    SkyVec3 outward{}; // unit vector from cube center toward face center
    SkyVec3 uAxis{};   // unit vector along +u (left -> right when viewed from inside)
    SkyVec3 vAxis{};   // unit vector along +v (top -> bottom when viewed from inside)
};

struct SkyDirectionSample {
    bool valid = false;
    bool hitOpenBottom = false;
    bool clampedToBottomEdge = false;
    SkyFace face = SkyFace::Front;
    float u = 0.f;
    float v = 0.f;
};

struct SkyCameraBasis {
    SkyVec3 right{};
    SkyVec3 up{};
    SkyVec3 forward{};
};

struct SkyQuadVertex {
    SkyVec3 position{};
    float u = 0.f;
    float v = 0.f;
};

// One skybox face quad in inward-facing D3D LH CW triangle-list order
// (compatible with D3D11Renderer::submitBatch frontCounterClockwise = false).
// Vertex order when viewed from inside the cube: 0=TopLeft, 1=TopRight, 2=BottomRight, 3=BottomLeft.
struct SkyFaceQuad {
    SkyFace face = SkyFace::Front;
    std::array<SkyQuadVertex, 4u> vertices{};
    std::array<std::uint32_t, 6u> indices{{0u, 1u, 2u, 0u, 2u, 3u}};
};

struct ParsedSkyFaceFilename {
    std::string stem;           // skybox stem preserving original case (e.g. "day2")
    std::string normalizedStem; // ASCII-lowercased skybox stem
    SkyFace face = SkyFace::Front;
    bool hadNumericPrefix = false; // true when a staged 4-digit "dddd-" prefix was stripped
};

namespace detail {
namespace sky_faces {

inline constexpr double kPi = 3.14159265358979323846;
inline constexpr double kHalfPi = 0.5 * kPi;
inline constexpr double kMinVectorLen = 1e-12;
inline constexpr double kMinBasisSine = 1e-6;
inline constexpr double kBasisUnitTol = 1e-3;
inline constexpr double kBasisOrthoTol = 1e-3;

struct Vec3d {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

inline double dot3(Vec3d a, Vec3d b) noexcept {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3d cross3(Vec3d a, Vec3d b) noexcept {
    return Vec3d{
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

inline bool isFiniteVec3(SkyVec3 v) noexcept {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline float normalizeSignedZero(float v) noexcept {
    return (v == 0.f) ? 0.f : v;
}

inline double clampDouble(double v, double lo, double hi) noexcept {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

inline float narrowFinite(double v, bool& ok) noexcept {
    if (!std::isfinite(v) ||
        std::abs(v) > static_cast<double>((std::numeric_limits<float>::max)())) {
        ok = false;
        return 0.f;
    }
    const float out = static_cast<float>(v);
    if (!std::isfinite(out)) {
        ok = false;
        return 0.f;
    }
    return normalizeSignedZero(out);
}

inline char asciiLower(char c) noexcept {
    if (c >= 'A' && c <= 'Z') {
        return static_cast<char>(c - 'A' + 'a');
    }
    return c;
}

inline bool isAsciiDigit(char c) noexcept {
    return c >= '0' && c <= '9';
}

inline bool isAsciiControl(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    return u < 0x20u || u == 0x7Fu;
}

inline std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(asciiLower(c));
    }
    return out;
}

inline std::string_view trimAsciiSpaces(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) {
        s.remove_prefix(1u);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) {
        s.remove_suffix(1u);
    }
    return s;
}

inline bool endsWithAscii(std::string_view s, std::string_view suffix) noexcept {
    return s.size() >= suffix.size() &&
           s.substr(s.size() - suffix.size()) == suffix;
}

inline bool startsWithIgnoreCaseAscii(std::string_view s, std::string_view lowerPrefix) noexcept {
    if (s.size() < lowerPrefix.size()) {
        return false;
    }
    for (std::size_t i = 0u; i < lowerPrefix.size(); ++i) {
        if (asciiLower(s[i]) != lowerPrefix[i]) {
            return false;
        }
    }
    return true;
}

inline bool hasFourDigitPrefix(std::string_view name) noexcept {
    return name.size() > 5u &&
           isAsciiDigit(name[0]) &&
           isAsciiDigit(name[1]) &&
           isAsciiDigit(name[2]) &&
           isAsciiDigit(name[3]) &&
           name[4] == '-';
}

inline bool isSafeSegment(std::string_view seg) noexcept {
    if (seg.empty() || seg == "." || seg == "..") {
        return false;
    }
    for (char c : seg) {
        if (c == '\0' || isAsciiControl(c) || c == '/' || c == '\\' || c == ':') {
            return false;
        }
    }
    return true;
}

inline bool isSafeStem(std::string_view stem) noexcept {
    if (!isSafeSegment(stem)) {
        return false;
    }
    bool allSpaces = true;
    for (char c : stem) {
        if (c != ' ') {
            allSpaces = false;
            break;
        }
    }
    return !allSpaces;
}

inline float mapUnitToUvBound(double unitCoord, SkyUvBounds bounds) noexcept {
    const double clamped = clampDouble(unitCoord, 0.0, 1.0);
    const double lo = static_cast<double>(bounds.minUv);
    const double hi = static_cast<double>(bounds.maxUv);
    const double mapped = lo + (hi - lo) * clamped;
    const float out = static_cast<float>(clampDouble(mapped, lo, hi));
    return normalizeSignedZero(out);
}

inline SkyFace selectHorizontalSideFace(double dx, double dz, double ax, double az) noexcept {
    if (az >= ax) {
        return (dz >= 0.0) ? SkyFace::Front : SkyFace::Back;
    }
    return (dx >= 0.0) ? SkyFace::Right : SkyFace::Left;
}

inline double computeHorizontalSideU(SkyFace face, double dx, double dz, double denom) noexcept {
    switch (face) {
        case SkyFace::Front:
            return 0.5 * (1.0 + dx / denom);
        case SkyFace::Right:
            return 0.5 * (1.0 - dz / denom);
        case SkyFace::Back:
            return 0.5 * (1.0 - dx / denom);
        case SkyFace::Left:
            return 0.5 * (1.0 + dz / denom);
        case SkyFace::Top:
            break;
    }
    return 0.5;
}

} // namespace sky_faces
} // namespace detail

// ---------------------------------------------------------------------------
// 1. Face metadata, validation, and D3D11 left-handed face bases
// ---------------------------------------------------------------------------

constexpr bool isValidSkyFace(SkyFace face) noexcept {
    return static_cast<std::uint8_t>(face) < static_cast<std::uint8_t>(kSkyFaceCount);
}

constexpr bool isValidSkyBottomPolicy(SkyBottomPolicy policy) noexcept {
    return policy == SkyBottomPolicy::RejectOpenBottom ||
           policy == SkyBottomPolicy::ClampToSideBottomEdge;
}

constexpr std::size_t skyFaceIndex(SkyFace face) noexcept {
    return static_cast<std::size_t>(face);
}

constexpr std::optional<SkyFace> skyFaceFromIndex(std::size_t index) noexcept {
    if (index >= kSkyFaceCount) {
        return std::nullopt;
    }
    return static_cast<SkyFace>(index);
}

constexpr std::string_view skyFaceSuffix(SkyFace face) noexcept {
    if (!isValidSkyFace(face)) {
        return {};
    }
    return kSkyFaceSuffixes[skyFaceIndex(face)];
}

constexpr std::string_view skyFaceName(SkyFace face) noexcept {
    if (!isValidSkyFace(face)) {
        return {};
    }
    return kSkyFaceNames[skyFaceIndex(face)];
}

// Returns the orthonormal inward-facing D3D11 LH basis for each of the 5 faces.
// Every valid face satisfies cross(uAxis, -vAxis) == outward and cross(uAxis, vAxis) == -outward.
constexpr SkyFaceBasis skyFaceBasis(SkyFace face) noexcept {
    switch (face) {
        case SkyFace::Front:
            return SkyFaceBasis{SkyFace::Front, {0.f, 0.f, 1.f}, {1.f, 0.f, 0.f}, {0.f, -1.f, 0.f}};
        case SkyFace::Left:
            return SkyFaceBasis{SkyFace::Left, {-1.f, 0.f, 0.f}, {0.f, 0.f, 1.f}, {0.f, -1.f, 0.f}};
        case SkyFace::Back:
            return SkyFaceBasis{SkyFace::Back, {0.f, 0.f, -1.f}, {-1.f, 0.f, 0.f}, {0.f, -1.f, 0.f}};
        case SkyFace::Right:
            return SkyFaceBasis{SkyFace::Right, {1.f, 0.f, 0.f}, {0.f, 0.f, -1.f}, {0.f, -1.f, 0.f}};
        case SkyFace::Top:
            return SkyFaceBasis{SkyFace::Top, {0.f, 1.f, 0.f}, {1.f, 0.f, 0.f}, {0.f, 0.f, 1.f}};
    }
    return SkyFaceBasis{};
}

// ---------------------------------------------------------------------------
// 2. Stock skybox naming and safe in-memory reference parsing
// ---------------------------------------------------------------------------

// Parses a stock face suffix or bare face name (case-insensitive ASCII):
// "_front"/"front", "_left"/"left", "_back"/"back", "_right"/"right", "_top"/"top".
// Rejects "_bottom"/"bottom" and any unrecognized token.
inline std::optional<SkyFace> parseSkyFaceSuffix(std::string_view token) noexcept {
    if (token.empty() || token.size() > 6u) {
        return std::nullopt;
    }
    for (char c : token) {
        if (c == '\0' || detail::sky_faces::isAsciiControl(c)) {
            return std::nullopt;
        }
    }
    auto eqIgnoreCase = [](std::string_view a, std::string_view lowerTarget) noexcept -> bool {
        if (a.size() != lowerTarget.size()) {
            return false;
        }
        for (std::size_t i = 0u; i < a.size(); ++i) {
            if (detail::sky_faces::asciiLower(a[i]) != lowerTarget[i]) {
                return false;
            }
        }
        return true;
    };
    for (std::size_t i = 0u; i < kSkyFaceCount; ++i) {
        if (eqIgnoreCase(token, kSkyFaceSuffixes[i]) || eqIgnoreCase(token, kSkyFaceNames[i])) {
            return static_cast<SkyFace>(i);
        }
    }
    return std::nullopt;
}

// Strips the stock ".stx" extension from a zone MapBackground%02d value (0x004F8D0A),
// e.g. "day.stx" -> "day", "night2.stx" -> "night2". Fails closed on unsafe or non-.stx inputs.
inline std::optional<std::string> stripStockSkyBackgroundExtension(std::string_view backgroundFile) {
    if (backgroundFile.size() <= 4u) {
        return std::nullopt;
    }
    for (char c : backgroundFile) {
        if (c == '\0' || detail::sky_faces::isAsciiControl(c)) {
            return std::nullopt;
        }
    }
    if (!detail::sky_faces::isSafeSegment(backgroundFile)) {
        return std::nullopt;
    }
    const std::string lower = detail::sky_faces::toLowerAscii(backgroundFile);
    if (!detail::sky_faces::endsWithAscii(lower, ".stx")) {
        return std::nullopt;
    }
    const std::string_view stem = backgroundFile.substr(0u, backgroundFile.size() - 4u);
    if (!detail::sky_faces::isSafeStem(stem)) {
        return std::nullopt;
    }
    return std::string(stem.data(), stem.size());
}

inline std::string makeStockSkyFaceStem(std::string_view skyboxStem, SkyFace face) {
    if (!isValidSkyFace(face)) {
        throw std::invalid_argument("invalid SkyFace");
    }
    if (!detail::sky_faces::isSafeStem(skyboxStem)) {
        throw std::invalid_argument("skyboxStem must be a safe non-empty filename stem");
    }
    const std::string_view suffix = skyFaceSuffix(face);
    std::string out;
    out.reserve(skyboxStem.size() + suffix.size());
    out.append(skyboxStem.data(), skyboxStem.size());
    out.append(suffix.data(), suffix.size());
    return out;
}

inline std::string makeStockSkyFaceFilename(std::string_view skyboxStem, SkyFace face) {
    std::string out = makeStockSkyFaceStem(skyboxStem, face);
    out.append(".stx");
    return out;
}

// Returns the 5 stock skybox filenames in 0x5FEC8C..0x5FECB3 load order
// (matching pp::makeStockSkyboxFaceFilenames in Native/core/stock_fog.hpp).
inline std::array<std::string, kSkyFaceCount> makeStockSkyFaceFilenames(std::string_view skyboxStem) {
    std::array<std::string, kSkyFaceCount> out{};
    for (std::size_t i = 0u; i < kSkyFaceCount; ++i) {
        out[i] = makeStockSkyFaceFilename(skyboxStem, kStockSkyLoadOrder[i]);
    }
    return out;
}

// Safely parses an in-memory stock skybox face label/path into (stem, SkyFace):
//   - "day_front.stx" -> ("day", Front, hadNumericPrefix=false)
//   - "2d art\\Skyboxes\\day2_top.stx" -> ("day2", Top, hadNumericPrefix=false)
//   - "file;2d art\\Skyboxes\\dawn_left.stx" -> ("dawn", Left, hadNumericPrefix=false)
//   - "0071-day_front.stx" -> ("day", Front, hadNumericPrefix=true)
//   - "dusk2_right" -> ("dusk2", Right, hadNumericPrefix=false)
// Performs no filesystem I/O and rejects traversal segments, embedded NUL, control bytes,
// empty stems, and non-five-face suffixes such as "_bottom".
inline std::optional<ParsedSkyFaceFilename> parseStockSkyFaceName(std::string_view reference) {
    if (reference.empty()) {
        return std::nullopt;
    }
    for (char c : reference) {
        if (c == '\0' || detail::sky_faces::isAsciiControl(c)) {
            return std::nullopt;
        }
    }
    std::string_view body = detail::sky_faces::trimAsciiSpaces(reference);
    if (body.empty()) {
        return std::nullopt;
    }
    if (detail::sky_faces::startsWithIgnoreCaseAscii(body, "file;")) {
        body.remove_prefix(5u);
        body = detail::sky_faces::trimAsciiSpaces(body);
        if (body.empty()) {
            return std::nullopt;
        }
    }
    if (body.back() == '/' || body.back() == '\\') {
        return std::nullopt;
    }

    std::string_view leaf;
    std::size_t pos = 0u;
    while (pos < body.size()) {
        while (pos < body.size() && (body[pos] == '/' || body[pos] == '\\')) {
            ++pos;
        }
        if (pos >= body.size()) {
            break;
        }
        const std::size_t start = pos;
        while (pos < body.size() && body[pos] != '/' && body[pos] != '\\') {
            ++pos;
        }
        const std::string_view seg = body.substr(start, pos - start);
        if (!detail::sky_faces::isSafeSegment(seg)) {
            return std::nullopt;
        }
        leaf = seg;
    }
    if (leaf.empty()) {
        return std::nullopt;
    }

    bool hadNumericPrefix = false;
    if (detail::sky_faces::hasFourDigitPrefix(leaf)) {
        leaf.remove_prefix(5u);
        hadNumericPrefix = true;
    }

    const std::string lowerLeaf = detail::sky_faces::toLowerAscii(leaf);
    std::size_t stemEnd = leaf.size();
    if (detail::sky_faces::endsWithAscii(lowerLeaf, ".stx") && leaf.size() > 4u) {
        stemEnd = leaf.size() - 4u;
    } else if (detail::sky_faces::endsWithAscii(lowerLeaf, ".jpg") && leaf.size() > 4u) {
        stemEnd = leaf.size() - 4u;
    } else if (detail::sky_faces::endsWithAscii(lowerLeaf, ".jpeg") && leaf.size() > 5u) {
        stemEnd = leaf.size() - 5u;
    }

    const std::string_view fullStem = leaf.substr(0u, stemEnd);
    const std::string_view lowerFullStem(lowerLeaf.data(), stemEnd);
    for (std::size_t i = 0u; i < kSkyFaceCount; ++i) {
        const std::string_view suffix = kSkyFaceSuffixes[i];
        if (fullStem.size() > suffix.size() &&
            detail::sky_faces::endsWithAscii(lowerFullStem, suffix)) {
            const std::string_view baseStem = fullStem.substr(0u, fullStem.size() - suffix.size());
            if (!detail::sky_faces::isSafeStem(baseStem)) {
                return std::nullopt;
            }
            ParsedSkyFaceFilename out{};
            out.stem.assign(baseStem.data(), baseStem.size());
            out.normalizedStem = detail::sky_faces::toLowerAscii(baseStem);
            out.face = static_cast<SkyFace>(i);
            out.hadNumericPrefix = hadNumericPrefix;
            return out;
        }
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------
// 3. UV bounds validation and half-texel inset helper
// ---------------------------------------------------------------------------

inline bool isValidSkyUvBounds(SkyUvBounds bounds) noexcept {
    if (!std::isfinite(bounds.minUv) || !std::isfinite(bounds.maxUv)) {
        return false;
    }
    return bounds.minUv >= 0.f && bounds.maxUv <= 1.f && bounds.minUv < bounds.maxUv;
}

// Computes exact half-texel inset [0.5 / N, 1.0 - 0.5 / N] for a square N x N face texture
// (requires N >= 2 so minUv < maxUv).
inline SkyUvBounds makeHalfTexelSkyUvBounds(std::uint32_t texelSize) {
    if (texelSize < 2u) {
        throw std::invalid_argument("texelSize must be at least 2 for half-texel UV bounds");
    }
    const double halfTexel = 0.5 / static_cast<double>(texelSize);
    const float lo = static_cast<float>(halfTexel);
    const float hi = static_cast<float>(1.0 - halfTexel);
    const SkyUvBounds bounds{lo, hi};
    if (!isValidSkyUvBounds(bounds) || !(lo > 0.f) || !(hi < 1.f)) {
        throw std::invalid_argument("texelSize produces collapsed float32 half-texel UV bounds");
    }
    return bounds;
}

// ---------------------------------------------------------------------------
// 4. Five-face direction <-> (face, u, v) mapping
// ---------------------------------------------------------------------------

// Maps any finite non-zero 3D world/sky direction to one of the 5 skybox faces and
// top-down D3D11 UV coordinates within uvBounds.
// Scale-invariant across the full binary32 exponent range via max-component normalization.
inline SkyDirectionSample mapDirectionToSkyFace(
    SkyVec3 direction,
    SkyBottomPolicy bottomPolicy = SkyBottomPolicy::RejectOpenBottom,
    SkyUvBounds uvBounds = kSkyUvUnit) noexcept {
    SkyDirectionSample out{};
    if (!detail::sky_faces::isFiniteVec3(direction) ||
        !isValidSkyBottomPolicy(bottomPolicy) ||
        !isValidSkyUvBounds(uvBounds)) {
        return out;
    }

    const double dx = static_cast<double>(direction.x);
    const double dy = static_cast<double>(direction.y);
    const double dz = static_cast<double>(direction.z);
    const double ax = std::abs(dx);
    const double ay = std::abs(dy);
    const double az = std::abs(dz);
    const double maxComp = (std::max)(ax, (std::max)(ay, az));
    if (!(maxComp > 0.0) || !std::isfinite(maxComp)) {
        return out;
    }

    const double horizMax = (std::max)(ax, az);

    // 1. Open -Y bottom face (strictly below the lower edges of all 4 side faces).
    if (dy < 0.0 && ay > horizMax) {
        out.hitOpenBottom = true;
        if (bottomPolicy == SkyBottomPolicy::RejectOpenBottom) {
            return out;
        }
        out.valid = true;
        out.clampedToBottomEdge = true;
        if (!(horizMax > 0.0)) {
            out.face = SkyFace::Front;
            out.u = detail::sky_faces::mapUnitToUvBound(0.5, uvBounds);
            out.v = detail::sky_faces::mapUnitToUvBound(1.0, uvBounds);
            return out;
        }
        const SkyFace sideFace = detail::sky_faces::selectHorizontalSideFace(dx, dz, ax, az);
        const double uUnit = detail::sky_faces::computeHorizontalSideU(sideFace, dx, dz, horizMax);
        out.face = sideFace;
        out.u = detail::sky_faces::mapUnitToUvBound(uUnit, uvBounds);
        out.v = detail::sky_faces::mapUnitToUvBound(1.0, uvBounds);
        return out;
    }

    const double nx = dx / maxComp;
    const double ny = dy / maxComp;
    const double nz = dz / maxComp;

    // 2. Top (+Y) face (takes deterministic priority on the upper y == max(|x|, |z|) seam).
    if (dy > 0.0 && ay >= horizMax) {
        out.valid = true;
        out.face = SkyFace::Top;
        out.u = detail::sky_faces::mapUnitToUvBound(0.5 * (1.0 + nx), uvBounds);
        out.v = detail::sky_faces::mapUnitToUvBound(0.5 * (1.0 + nz), uvBounds);
        return out;
    }

    // 3. Four vertical side faces (Front +Z, Right +X, Back -Z, Left -X).
    const SkyFace sideFace = detail::sky_faces::selectHorizontalSideFace(dx, dz, ax, az);
    const double uUnit = detail::sky_faces::computeHorizontalSideU(sideFace, nx, nz, 1.0);
    const double vUnit = 0.5 * (1.0 - ny);
    out.valid = true;
    out.face = sideFace;
    out.u = detail::sky_faces::mapUnitToUvBound(uUnit, uvBounds);
    out.v = detail::sky_faces::mapUnitToUvBound(vUnit, uvBounds);
    return out;
}

// Inverse mapping from (face, u, v) within uvBounds to the corresponding point on the
// unit cube [-1, +1]^3. Returns std::nullopt on invalid face, bounds, or out-of-range UV.
inline std::optional<SkyVec3> skyFaceUvToCubePoint(
    SkyFace face,
    float u,
    float v,
    SkyUvBounds uvBounds = kSkyUvUnit) noexcept {
    if (!isValidSkyFace(face) || !isValidSkyUvBounds(uvBounds) ||
        !std::isfinite(u) || !std::isfinite(v)) {
        return std::nullopt;
    }
    if (u < uvBounds.minUv || u > uvBounds.maxUv ||
        v < uvBounds.minUv || v > uvBounds.maxUv) {
        return std::nullopt;
    }

    const double lo = static_cast<double>(uvBounds.minUv);
    const double span = static_cast<double>(uvBounds.maxUv) - lo;
    if (!(span > 0.0) || !std::isfinite(span)) {
        return std::nullopt;
    }

    const double uUnit = detail::sky_faces::clampDouble((static_cast<double>(u) - lo) / span, 0.0, 1.0);
    const double vUnit = detail::sky_faces::clampDouble((static_cast<double>(v) - lo) / span, 0.0, 1.0);
    const double su = 2.0 * uUnit - 1.0;
    const double sv = 2.0 * vUnit - 1.0;

    const SkyFaceBasis b = skyFaceBasis(face);
    const double px = static_cast<double>(b.outward.x) +
                      su * static_cast<double>(b.uAxis.x) +
                      sv * static_cast<double>(b.vAxis.x);
    const double py = static_cast<double>(b.outward.y) +
                      su * static_cast<double>(b.uAxis.y) +
                      sv * static_cast<double>(b.vAxis.y);
    const double pz = static_cast<double>(b.outward.z) +
                      su * static_cast<double>(b.uAxis.z) +
                      sv * static_cast<double>(b.vAxis.z);

    bool ok = true;
    const SkyVec3 out{
        detail::sky_faces::narrowFinite(px, ok),
        detail::sky_faces::narrowFinite(py, ok),
        detail::sky_faces::narrowFinite(pz, ok),
    };
    if (!ok) {
        return std::nullopt;
    }
    return out;
}

// Inverse mapping from (face, u, v) within uvBounds to a unit 3D direction vector.
inline std::optional<SkyVec3> skyFaceUvToDirection(
    SkyFace face,
    float u,
    float v,
    SkyUvBounds uvBounds = kSkyUvUnit) noexcept {
    const std::optional<SkyVec3> cubePt = skyFaceUvToCubePoint(face, u, v, uvBounds);
    if (!cubePt.has_value()) {
        return std::nullopt;
    }
    const double px = static_cast<double>(cubePt->x);
    const double py = static_cast<double>(cubePt->y);
    const double pz = static_cast<double>(cubePt->z);
    const double len = std::sqrt(px * px + py * py + pz * pz);
    if (!(len > detail::sky_faces::kMinVectorLen) || !std::isfinite(len)) {
        return std::nullopt;
    }
    bool ok = true;
    const SkyVec3 out{
        detail::sky_faces::narrowFinite(px / len, ok),
        detail::sky_faces::narrowFinite(py / len, ok),
        detail::sky_faces::narrowFinite(pz / len, ok),
    };
    if (!ok) {
        return std::nullopt;
    }
    return out;
}

// ---------------------------------------------------------------------------
// 5. D3D11 camera basis, horizon projection, and viewport ray helpers
// ---------------------------------------------------------------------------

// Builds an orthonormal D3D left-handed camera basis matching Native/core/camera.cpp:
//   forward = normalize(lookDirection)
//   right   = normalize(cross(upHint, forward))
//   up      = normalize(cross(forward, right))
inline std::optional<SkyCameraBasis> makeSkyCameraBasis(SkyVec3 lookDirection,
                                                        SkyVec3 upHint) noexcept {
    if (!detail::sky_faces::isFiniteVec3(lookDirection) ||
        !detail::sky_faces::isFiniteVec3(upHint)) {
        return std::nullopt;
    }
    const detail::sky_faces::Vec3d rawF{
        static_cast<double>(lookDirection.x),
        static_cast<double>(lookDirection.y),
        static_cast<double>(lookDirection.z),
    };
    const detail::sky_faces::Vec3d rawU{
        static_cast<double>(upHint.x),
        static_cast<double>(upHint.y),
        static_cast<double>(upHint.z),
    };
    const double fLen = std::sqrt(detail::sky_faces::dot3(rawF, rawF));
    const double uLen = std::sqrt(detail::sky_faces::dot3(rawU, rawU));
    if (!std::isfinite(fLen) || fLen < detail::sky_faces::kMinVectorLen ||
        !std::isfinite(uLen) || uLen < detail::sky_faces::kMinVectorLen) {
        return std::nullopt;
    }
    const detail::sky_faces::Vec3d fwd{rawF.x / fLen, rawF.y / fLen, rawF.z / fLen};
    const detail::sky_faces::Vec3d upN{rawU.x / uLen, rawU.y / uLen, rawU.z / uLen};

    const detail::sky_faces::Vec3d rawR = detail::sky_faces::cross3(upN, fwd);
    const double rLen = std::sqrt(detail::sky_faces::dot3(rawR, rawR));
    if (!std::isfinite(rLen) || rLen < detail::sky_faces::kMinBasisSine) {
        return std::nullopt;
    }
    const detail::sky_faces::Vec3d right{rawR.x / rLen, rawR.y / rLen, rawR.z / rLen};

    const detail::sky_faces::Vec3d rawOrthoUp = detail::sky_faces::cross3(fwd, right);
    const double orthoLen = std::sqrt(detail::sky_faces::dot3(rawOrthoUp, rawOrthoUp));
    if (!std::isfinite(orthoLen) || orthoLen < detail::sky_faces::kMinVectorLen) {
        return std::nullopt;
    }
    const detail::sky_faces::Vec3d up{
        rawOrthoUp.x / orthoLen,
        rawOrthoUp.y / orthoLen,
        rawOrthoUp.z / orthoLen,
    };

    bool ok = true;
    const SkyCameraBasis basis{
        SkyVec3{
            detail::sky_faces::narrowFinite(right.x, ok),
            detail::sky_faces::narrowFinite(right.y, ok),
            detail::sky_faces::narrowFinite(right.z, ok),
        },
        SkyVec3{
            detail::sky_faces::narrowFinite(up.x, ok),
            detail::sky_faces::narrowFinite(up.y, ok),
            detail::sky_faces::narrowFinite(up.z, ok),
        },
        SkyVec3{
            detail::sky_faces::narrowFinite(fwd.x, ok),
            detail::sky_faces::narrowFinite(fwd.y, ok),
            detail::sky_faces::narrowFinite(fwd.z, ok),
        },
    };
    if (!ok) {
        return std::nullopt;
    }
    return basis;
}

inline bool isValidSkyCameraBasis(const SkyCameraBasis& basis) noexcept {
    if (!detail::sky_faces::isFiniteVec3(basis.right) ||
        !detail::sky_faces::isFiniteVec3(basis.up) ||
        !detail::sky_faces::isFiniteVec3(basis.forward)) {
        return false;
    }
    const detail::sky_faces::Vec3d r{basis.right.x, basis.right.y, basis.right.z};
    const detail::sky_faces::Vec3d u{basis.up.x, basis.up.y, basis.up.z};
    const detail::sky_faces::Vec3d f{basis.forward.x, basis.forward.y, basis.forward.z};

    const double rLen = std::sqrt(detail::sky_faces::dot3(r, r));
    const double uLen = std::sqrt(detail::sky_faces::dot3(u, u));
    const double fLen = std::sqrt(detail::sky_faces::dot3(f, f));
    if (!std::isfinite(rLen) || !std::isfinite(uLen) || !std::isfinite(fLen)) {
        return false;
    }
    if (std::abs(rLen - 1.0) > detail::sky_faces::kBasisUnitTol ||
        std::abs(uLen - 1.0) > detail::sky_faces::kBasisUnitTol ||
        std::abs(fLen - 1.0) > detail::sky_faces::kBasisUnitTol) {
        return false;
    }
    if (std::abs(detail::sky_faces::dot3(r, u)) > detail::sky_faces::kBasisOrthoTol ||
        std::abs(detail::sky_faces::dot3(r, f)) > detail::sky_faces::kBasisOrthoTol ||
        std::abs(detail::sky_faces::dot3(u, f)) > detail::sky_faces::kBasisOrthoTol) {
        return false;
    }
    // Positive left-handed triple product: dot(cross(right, up), forward) == +1.
    const double det = detail::sky_faces::dot3(detail::sky_faces::cross3(r, u), f);
    return std::isfinite(det) && det > (1.0 - 1e-2);
}

// Computes the normalized viewport Y of the level horizon (0 = top, 0.5 = center, 1 = bottom)
// for a no-roll perspective camera, matching D3D11Renderer::drawBoundarySky (Native/renderer/d3d11.cpp).
inline std::optional<float> skyHorizonViewportY(float pitchRadians,
                                                float verticalFovRadians) noexcept {
    if (!std::isfinite(pitchRadians) || !std::isfinite(verticalFovRadians)) {
        return std::nullopt;
    }
    const double pitch = static_cast<double>(pitchRadians);
    const double fov = static_cast<double>(verticalFovRadians);
    if (!(std::abs(pitch) < detail::sky_faces::kHalfPi) ||
        !(fov > 0.0 && fov < detail::sky_faces::kPi)) {
        return std::nullopt;
    }
    const double tanPitch = std::tan(pitch);
    const double tanHalfFov = std::tan(0.5 * fov);
    if (!std::isfinite(tanPitch) || !std::isfinite(tanHalfFov) || !(tanHalfFov > 0.0)) {
        return std::nullopt;
    }
    const double horizonY = 0.5 + 0.5 * (tanPitch / tanHalfFov);
    bool ok = true;
    const float out = detail::sky_faces::narrowFinite(horizonY, ok);
    if (!ok) {
        return std::nullopt;
    }
    return out;
}

// Computes the world-space unit sky ray for normalized D3D11 viewport coordinates
// (viewportU in [0, 1] left->right, viewportV in [0, 1] top->bottom; any finite values accepted)
// using Native/core/camera.hpp perspective projection math.
inline std::optional<SkyVec3> computeSkyViewRay(const SkyCameraBasis& basis,
                                                float verticalFovRadians,
                                                float aspectRatio,
                                                float viewportU,
                                                float viewportV) noexcept {
    if (!isValidSkyCameraBasis(basis) ||
        !std::isfinite(verticalFovRadians) ||
        !std::isfinite(aspectRatio) ||
        !std::isfinite(viewportU) ||
        !std::isfinite(viewportV)) {
        return std::nullopt;
    }
    const double fov = static_cast<double>(verticalFovRadians);
    const double aspect = static_cast<double>(aspectRatio);
    if (!(fov > 0.0 && fov < detail::sky_faces::kPi) || !(aspect > 0.0)) {
        return std::nullopt;
    }
    const double tanHalfFov = std::tan(0.5 * fov);
    if (!std::isfinite(tanHalfFov) || !(tanHalfFov > 0.0)) {
        return std::nullopt;
    }

    const double ndcX = 2.0 * static_cast<double>(viewportU) - 1.0;
    const double ndcY = 1.0 - 2.0 * static_cast<double>(viewportV);
    const double vx = ndcX * aspect * tanHalfFov;
    const double vy = ndcY * tanHalfFov;
    if (!std::isfinite(vx) || !std::isfinite(vy)) {
        return std::nullopt;
    }

    const double dx = vx * static_cast<double>(basis.right.x) +
                      vy * static_cast<double>(basis.up.x) +
                      static_cast<double>(basis.forward.x);
    const double dy = vx * static_cast<double>(basis.right.y) +
                      vy * static_cast<double>(basis.up.y) +
                      static_cast<double>(basis.forward.y);
    const double dz = vx * static_cast<double>(basis.right.z) +
                      vy * static_cast<double>(basis.up.z) +
                      static_cast<double>(basis.forward.z);
    const double len = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (!std::isfinite(len) || !(len > detail::sky_faces::kMinVectorLen)) {
        return std::nullopt;
    }

    bool ok = true;
    const SkyVec3 out{
        detail::sky_faces::narrowFinite(dx / len, ok),
        detail::sky_faces::narrowFinite(dy / len, ok),
        detail::sky_faces::narrowFinite(dz / len, ok),
    };
    if (!ok) {
        return std::nullopt;
    }
    return out;
}

// ---------------------------------------------------------------------------
// 6. Five-face skybox quad geometry builder for D3D11Renderer::submitBatch
// ---------------------------------------------------------------------------

// Builds one inward-facing D3D11 LH CW skybox face quad centered at `center` with
// half-extent `halfExtent` (> 0). Corner UVs use `uvBounds` (default [0, 1], or
// kStockSkyUvInset [0, 0.999] matching SkyHelper_50BCD0).
inline std::optional<SkyFaceQuad> buildSkyFaceQuad(
    SkyFace face,
    float halfExtent = 1.f,
    SkyVec3 center = {},
    SkyUvBounds uvBounds = kSkyUvUnit) noexcept {
    if (!isValidSkyFace(face) ||
        !std::isfinite(halfExtent) || !(halfExtent > 0.f) ||
        !detail::sky_faces::isFiniteVec3(center) ||
        !isValidSkyUvBounds(uvBounds)) {
        return std::nullopt;
    }

    const SkyFaceBasis b = skyFaceBasis(face);
    const double h = static_cast<double>(halfExtent);
    const double cx = static_cast<double>(center.x);
    const double cy = static_cast<double>(center.y);
    const double cz = static_cast<double>(center.z);

    // Corner signs (su, sv) for 0=TopLeft, 1=TopRight, 2=BottomRight, 3=BottomLeft.
    struct CornerSign {
        double su;
        double sv;
    };
    static constexpr std::array<CornerSign, 4u> kCornerSigns{{
        {-1.0, -1.0},
        {1.0, -1.0},
        {1.0, 1.0},
        {-1.0, 1.0},
    }};
    const std::array<SkyUv, 4u> cornerUvs{{
        {uvBounds.minUv, uvBounds.minUv},
        {uvBounds.maxUv, uvBounds.minUv},
        {uvBounds.maxUv, uvBounds.maxUv},
        {uvBounds.minUv, uvBounds.maxUv},
    }};

    SkyFaceQuad quad{};
    quad.face = face;
    quad.indices = {{0u, 1u, 2u, 0u, 2u, 3u}};

    bool ok = true;
    for (std::size_t i = 0u; i < 4u; ++i) {
        const double su = kCornerSigns[i].su;
        const double sv = kCornerSigns[i].sv;
        const double px = cx + h * (static_cast<double>(b.outward.x) +
                                    su * static_cast<double>(b.uAxis.x) +
                                    sv * static_cast<double>(b.vAxis.x));
        const double py = cy + h * (static_cast<double>(b.outward.y) +
                                    su * static_cast<double>(b.uAxis.y) +
                                    sv * static_cast<double>(b.vAxis.y));
        const double pz = cz + h * (static_cast<double>(b.outward.z) +
                                    su * static_cast<double>(b.uAxis.z) +
                                    sv * static_cast<double>(b.vAxis.z));
        quad.vertices[i] = SkyQuadVertex{
            SkyVec3{
                detail::sky_faces::narrowFinite(px, ok),
                detail::sky_faces::narrowFinite(py, ok),
                detail::sky_faces::narrowFinite(pz, ok),
            },
            cornerUvs[i].u,
            cornerUvs[i].v,
        };
    }
    if (!ok) {
        return std::nullopt;
    }
    return quad;
}

// Builds all 5 faces of the open-bottom skybox cube in either stock load order
// (Front, Left, Back, Right, Top) or SkyHelper_50BCD0 draw order (Top, Front, Right, Back, Left).
inline std::optional<std::array<SkyFaceQuad, kSkyFaceCount>> buildFiveFaceSkybox(
    float halfExtent = 1.f,
    SkyVec3 center = {},
    SkyUvBounds uvBounds = kSkyUvUnit,
    bool useStockDrawOrder = false) noexcept {
    const auto& order = useStockDrawOrder ? kStockSkyDrawOrder : kStockSkyLoadOrder;
    std::array<SkyFaceQuad, kSkyFaceCount> quads{};
    for (std::size_t i = 0u; i < kSkyFaceCount; ++i) {
        const std::optional<SkyFaceQuad> q = buildSkyFaceQuad(order[i], halfExtent, center, uvBounds);
        if (!q.has_value()) {
            return std::nullopt;
        }
        quads[i] = *q;
    }
    return quads;
}

} // namespace pp
