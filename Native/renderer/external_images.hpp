#pragma once

#include "assets.hpp"
#include "core/stex.hpp"
#include "core/texture_upload.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <map>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(_WIN32) && !defined(PP_EXTERNAL_IMAGES_CPU_ONLY) && !defined(PP_PLACED_MODELS_CPU_ONLY)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>
#ifdef DrawState
#undef DrawState
#endif
#if defined(_MSC_VER)
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#endif
#define PP_EXTERNAL_IMAGES_HAS_WIC 1
#endif

namespace pp {

inline constexpr std::uint64_t kMaxExternalImageFileBytes = 64u * 1024u * 1024u;
inline constexpr std::size_t kMaxExternalImageDirDepth = 32u;
inline constexpr std::uint8_t kDefaultCutoutBleedAlphaThreshold = 16u;
inline constexpr std::uint32_t kDefaultCutoutBleedPasses = 4u;

enum class ExternalImageMatchStatus : std::uint8_t {
    NotApplicable = 0,
    NoImageRoot = 1,
    BoundRgbOnly = 2,
    BoundRgbAndAlpha = 3,
    MissingRgb = 4,
    AmbiguousRgb = 5,
    MissingAlphaCompanion = 6,
    AmbiguousAlphaCompanion = 7,
};

inline const char* externalImageMatchStatusLabel(ExternalImageMatchStatus status) noexcept {
    switch (status) {
        case ExternalImageMatchStatus::NotApplicable:
            return "not_applicable";
        case ExternalImageMatchStatus::NoImageRoot:
            return "no_image_root";
        case ExternalImageMatchStatus::BoundRgbOnly:
            return "bound_rgb_only";
        case ExternalImageMatchStatus::BoundRgbAndAlpha:
            return "bound_rgb_and_alpha";
        case ExternalImageMatchStatus::MissingRgb:
            return "missing_rgb";
        case ExternalImageMatchStatus::AmbiguousRgb:
            return "ambiguous_rgb";
        case ExternalImageMatchStatus::MissingAlphaCompanion:
            return "missing_alpha_companion";
        case ExternalImageMatchStatus::AmbiguousAlphaCompanion:
            return "ambiguous_alpha_companion";
    }
    return "unknown";
}

struct ExternalImageEntry {
    std::uint32_t imageId = 0u;
    fs::path filePath;
    std::string relativePath;        // forward-slash relative path from root (preserving case)
    std::string normalizedRelPath;   // ASCII-lowercased forward-slash relative path
    std::string normalizedDir;       // ASCII-lowercased forward-slash parent dir ("" if root)
    std::string filename;            // leaf filename (preserving case)
    std::string normalizedFilename;  // ASCII-lowercased leaf filename
    std::string normalizedStem;      // ASCII-lowercased stem without .jpg/.jpeg extension
    bool isAlphaCompanion = false;   // normalizedStem ends with "_alpha"/"_mask", or same-dir paired "_a"
};

struct ExternalImageCorpus {
    fs::path rootPath;
    std::vector<ExternalImageEntry> entries;
    std::unordered_map<std::uint32_t, std::size_t> idToEntry;
    std::map<std::string, std::size_t> relPathMap;
    std::map<std::string, std::vector<std::size_t>> filenameMap;
    std::map<std::string, std::vector<std::size_t>> stemMap;
    std::map<std::pair<std::string, std::string>, std::vector<std::size_t>> dirAndStemMap;
    std::size_t rgbCandidateCount = 0u;
    std::size_t alphaCompanionCount = 0u;
    std::size_t skippedSymlinks = 0u;
    std::size_t skippedUnsafePaths = 0u;
    std::size_t skippedNonJpeg = 0u;
    std::size_t directoriesVisited = 0u;
};

struct ExternalImageMatchResult {
    ExternalImageMatchStatus status = ExternalImageMatchStatus::NotApplicable;
    std::uint32_t rgbImageId = 0u;
    fs::path rgbPath;
    std::string rgbRelativePath;
    std::uint32_t alphaImageId = 0u;
    fs::path alphaPath;
    std::string alphaRelativePath;
    std::string detail;

    bool bound() const noexcept {
        return status == ExternalImageMatchStatus::BoundRgbOnly ||
               status == ExternalImageMatchStatus::BoundRgbAndAlpha;
    }

    bool hasAlpha() const noexcept {
        return status == ExternalImageMatchStatus::BoundRgbAndAlpha &&
               !alphaPath.empty();
    }
};

struct ExternalMipGenOptions {
    bool hasAlpha = false;
    bool preserveCutoutCoverage = false;
    float cutoutAlphaReference = 0.5f;
    std::uint8_t bleedAlphaThreshold = kDefaultCutoutBleedAlphaThreshold;
    std::uint32_t bleedPasses = kDefaultCutoutBleedPasses;
};

namespace detail {
namespace external_images {

inline char asciiLower(char c) noexcept {
    if (c >= 'A' && c <= 'Z') {
        return static_cast<char>(c - 'A' + 'a');
    }
    return c;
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

inline bool isSafePathSegment(std::string_view seg) noexcept {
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

inline bool isAlphaCompanionStem(std::string_view lowerStem) noexcept {
    return (lowerStem.size() > 6u && endsWithAscii(lowerStem, "_alpha")) ||
           (lowerStem.size() > 5u && endsWithAscii(lowerStem, "_mask"));
}

inline bool isShortAlphaSuffixStem(std::string_view lowerStem) noexcept {
    return lowerStem.size() > 2u && endsWithAscii(lowerStem, "_a");
}

inline std::optional<std::string> stripJpegExtensionLower(std::string_view lowerFilename) {
    if (endsWithAscii(lowerFilename, ".jpg") && lowerFilename.size() > 4u) {
        return std::string(lowerFilename.substr(0u, lowerFilename.size() - 4u));
    }
    if (endsWithAscii(lowerFilename, ".jpeg") && lowerFilename.size() > 5u) {
        return std::string(lowerFilename.substr(0u, lowerFilename.size() - 5u));
    }
    return std::nullopt;
}

inline std::optional<std::string> extractSafeLowerFilename(std::string_view raw) {
    if (raw.empty()) {
        return std::nullopt;
    }
    for (char c : raw) {
        if (c == '\0' || isAsciiControl(c)) {
            return std::nullopt;
        }
    }
    std::string_view body = trimAsciiSpaces(raw);
    if (body.empty()) {
        return std::nullopt;
    }
    if (startsWithIgnoreCaseAscii(body, "file;")) {
        body.remove_prefix(5u);
        body = trimAsciiSpaces(body);
        if (body.empty()) {
            return std::nullopt;
        }
    }
    if (body.back() == '/' || body.back() == '\\') {
        return std::nullopt;
    }

    std::string lastSegment;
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
        if (seg == "." || seg == "..") {
            return std::nullopt;
        }
        lastSegment = toLowerAscii(seg);
    }
    if (lastSegment.empty() || !isSafePathSegment(lastSegment)) {
        return std::nullopt;
    }
    return lastSegment;
}

inline std::optional<std::string> extractSafeLowerStexStem(std::string_view raw) {
    const std::optional<std::string> lastSegment = extractSafeLowerFilename(raw);
    if (!lastSegment.has_value()) {
        return std::nullopt;
    }

    static constexpr std::array<std::string_view, 10> kKnownExts = {
        ".stx", ".jpg", ".jpeg", ".tga", ".bmp", ".pcx", ".dds", ".tif", ".tiff", ".png",
    };
    for (std::string_view ext : kKnownExts) {
        if (endsWithAscii(*lastSegment, ext) && lastSegment->size() > ext.size()) {
            return lastSegment->substr(0u, lastSegment->size() - ext.size());
        }
    }
    return *lastSegment;
}

// Extracts an optional normalized relative path stem suffix (containing at least one '/')
// from a metadata path hint (e.g. "models\\trees\\sprites\\seaweed01.stx" ->
// "models/trees/sprites/seaweed01") strictly in memory without touching the filesystem.
inline std::optional<std::string> extractSafeRelPathStemHint(std::string_view rawHint) {
    if (rawHint.empty()) {
        return std::nullopt;
    }
    for (char c : rawHint) {
        if (c == '\0' || isAsciiControl(c)) {
            return std::nullopt;
        }
    }
    std::string_view body = trimAsciiSpaces(rawHint);
    if (startsWithIgnoreCaseAscii(body, "file;")) {
        body.remove_prefix(5u);
        body = trimAsciiSpaces(body);
    }
    if (body.empty() || body.find(':') != std::string_view::npos) {
        return std::nullopt;
    }
    if (body.find_first_of("/\\") == std::string_view::npos) {
        return std::nullopt;
    }
    if (body.back() == '/' || body.back() == '\\') {
        return std::nullopt;
    }

    std::vector<std::string> segments;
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
        if (!isSafePathSegment(seg)) {
            return std::nullopt;
        }
        segments.push_back(toLowerAscii(seg));
    }
    if (segments.size() < 2u) {
        return std::nullopt;
    }

    std::string& leaf = segments.back();
    static constexpr std::array<std::string_view, 10> kKnownExts = {
        ".stx", ".jpg", ".jpeg", ".tga", ".bmp", ".pcx", ".dds", ".tif", ".tiff", ".png",
    };
    for (std::string_view ext : kKnownExts) {
        if (endsWithAscii(leaf, ext) && leaf.size() > ext.size()) {
            leaf.resize(leaf.size() - ext.size());
            break;
        }
    }
    if (leaf.empty()) {
        return std::nullopt;
    }

    std::string joined;
    for (std::size_t i = 0u; i < segments.size(); ++i) {
        if (i > 0u) {
            joined.push_back('/');
        }
        joined += segments[i];
    }
    return joined;
}

inline std::string entryNormalizedRelStem(const ExternalImageEntry& entry) {
    if (entry.normalizedDir.empty()) {
        return entry.normalizedStem;
    }
    return entry.normalizedDir + "/" + entry.normalizedStem;
}

struct SafeExternRgbHint {
    std::string lowerFilename;
    std::string lowerStem;
    std::optional<std::string> lowerRelStem;
};

// Parses an explicit STEX ExternRGBMIP-0 hint strictly in memory (never touching the filesystem).
// Accepts only a safe bare JPEG filename (e.g. "Triceratops_eggs.jpg") or a safe relative path
// ending in .jpg/.jpeg (e.g. "world models\\eggs\\Triceratops_eggs.jpg"). Rejects empty values,
// NUL/control bytes, drive/ADS colons, leading/trailing/empty path separators, "."/".." segments,
// and non-JPEG extensions.
inline std::optional<SafeExternRgbHint> parseSafeExternRgbHint(std::string_view rawHint) {
    if (rawHint.empty()) {
        return std::nullopt;
    }
    for (char c : rawHint) {
        if (c == '\0' || isAsciiControl(c)) {
            return std::nullopt;
        }
    }
    const std::string_view body = trimAsciiSpaces(rawHint);
    if (body.empty() || body.find(':') != std::string_view::npos) {
        return std::nullopt;
    }
    if (body.front() == '/' || body.front() == '\\' ||
        body.back() == '/' || body.back() == '\\') {
        return std::nullopt;
    }

    std::vector<std::string> segments;
    std::size_t pos = 0u;
    while (pos < body.size()) {
        const std::size_t start = pos;
        while (pos < body.size() && body[pos] != '/' && body[pos] != '\\') {
            ++pos;
        }
        const std::string_view seg = body.substr(start, pos - start);
        if (!isSafePathSegment(seg)) {
            return std::nullopt;
        }
        segments.push_back(toLowerAscii(seg));
        if (pos < body.size()) {
            ++pos;
            if (pos >= body.size()) {
                return std::nullopt;
            }
        }
    }
    if (segments.empty()) {
        return std::nullopt;
    }

    const std::string lowerFilename = segments.back();
    const std::optional<std::string> lowerStem = stripJpegExtensionLower(lowerFilename);
    if (!lowerStem.has_value() || lowerStem->empty()) {
        return std::nullopt;
    }

    SafeExternRgbHint parsed{};
    parsed.lowerFilename = lowerFilename;
    parsed.lowerStem = *lowerStem;
    if (segments.size() >= 2u) {
        std::string joined;
        for (std::size_t i = 0u; i + 1u < segments.size(); ++i) {
            if (i > 0u) {
                joined.push_back('/');
            }
            joined += segments[i];
        }
        joined.push_back('/');
        joined += *lowerStem;
        parsed.lowerRelStem = std::move(joined);
    }
    return parsed;
}

inline bool relStemMatchesSuffixBoundary(std::string_view fullRelStem,
                                         std::string_view suffixRelStem) noexcept {
    if (fullRelStem.size() < suffixRelStem.size()) {
        return false;
    }
    if (!endsWithAscii(fullRelStem, suffixRelStem)) {
        return false;
    }
    if (fullRelStem.size() == suffixRelStem.size()) {
        return true;
    }
    return fullRelStem[fullRelStem.size() - suffixRelStem.size() - 1u] == '/';
}

inline std::string summarizeCandidatePaths(const ExternalImageCorpus& corpus,
                                           const std::vector<std::size_t>& indices) {
    std::ostringstream oss;
    oss << indices.size() << " candidates: ";
    const std::size_t limit = (std::min)(indices.size(), std::size_t{4u});
    for (std::size_t i = 0u; i < limit; ++i) {
        if (i > 0u) {
            oss << ", ";
        }
        oss << corpus.entries[indices[i]].relativePath;
    }
    if (indices.size() > limit) {
        oss << ", ...";
    }
    return oss.str();
}

inline bool alphaTagHintMatchesStem(std::string_view alphaTagHint,
                                    std::string_view targetLowerStem) {
    if (alphaTagHint.empty() || targetLowerStem.empty()) {
        return false;
    }
    const std::optional<std::string> hintStem = extractSafeLowerStexStem(alphaTagHint);
    return hintStem.has_value() && *hintStem == targetLowerStem;
}

inline std::optional<std::size_t> disambiguateAlphaCandidateByTag(
    const ExternalImageCorpus& corpus,
    const std::vector<std::size_t>& alphaCandidates,
    std::string_view alphaTagHint) {
    if (alphaCandidates.empty() || alphaTagHint.empty()) {
        return std::nullopt;
    }

    std::vector<std::size_t> narrowed;
    const std::optional<std::string> hintFilename = extractSafeLowerFilename(alphaTagHint);
    if (hintFilename.has_value()) {
        for (std::size_t idx : alphaCandidates) {
            if (corpus.entries[idx].normalizedFilename == *hintFilename) {
                narrowed.push_back(idx);
            }
        }
    }
    if (narrowed.empty()) {
        const std::optional<std::string> hintStem = extractSafeLowerStexStem(alphaTagHint);
        if (hintStem.has_value()) {
            for (std::size_t idx : alphaCandidates) {
                if (corpus.entries[idx].normalizedStem == *hintStem) {
                    narrowed.push_back(idx);
                }
            }
        }
    }
    if (narrowed.size() == 1u) {
        return narrowed[0];
    }
    return std::nullopt;
}

inline bool isRegularFileByteIdentical(const fs::path& filePath,
                                       const std::vector<std::uint8_t>& expectedBytes) noexcept {
    if (filePath.empty() || expectedBytes.empty()) {
        return false;
    }
    try {
        std::error_code ec;
        const fs::file_status st = fs::symlink_status(filePath, ec);
        if (ec || fs::is_symlink(st) || !fs::is_regular_file(st)) {
            return false;
        }
        const std::uintmax_t fileSize = fs::file_size(filePath, ec);
        if (ec || fileSize != static_cast<std::uintmax_t>(expectedBytes.size())) {
            return false;
        }

        std::ifstream in(filePath, std::ios::binary);
        if (!in) {
            return false;
        }
        constexpr std::size_t kChunkBytes = 4096u;
        std::array<char, kChunkBytes> chunk{};
        std::size_t offset = 0u;
        while (offset < expectedBytes.size()) {
            const std::size_t want =
                (std::min)(kChunkBytes, expectedBytes.size() - offset);
            in.read(chunk.data(), static_cast<std::streamsize>(want));
            if (!in || in.gcount() < 0 || static_cast<std::size_t>(in.gcount()) != want) {
                return false;
            }
            if (std::memcmp(chunk.data(), expectedBytes.data() + offset, want) != 0) {
                return false;
            }
            offset += want;
        }
        char extra = '\0';
        const bool readExtra = static_cast<bool>(in.read(&extra, 1));
        if (readExtra && in.gcount() > 0) {
            return false;
        }
        return in.eof() && !in.bad();
    } catch (...) {
        return false;
    }
}

#if defined(PP_EXTERNAL_IMAGES_HAS_WIC)

template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() noexcept { reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    ComPtr(ComPtr&& other) noexcept : ptr_(other.ptr_) {
        other.ptr_ = nullptr;
    }

    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    T* get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

    T** put() noexcept {
        reset();
        return &ptr_;
    }

    void reset() noexcept {
        if (ptr_) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }

private:
    T* ptr_ = nullptr;
};

struct WicComScope {
    HRESULT hr = E_FAIL;
    bool active = false;

    WicComScope() noexcept : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {
        active = SUCCEEDED(hr);
    }

    ~WicComScope() noexcept {
        if (active) {
            CoUninitialize();
        }
    }

    bool usable() const noexcept {
        return SUCCEEDED(hr) || hr == RPC_E_CHANGED_MODE;
    }

    WicComScope(const WicComScope&) = delete;
    WicComScope& operator=(const WicComScope&) = delete;
};

inline std::string formatHResult(const char* context, HRESULT hr) {
    std::ostringstream oss;
    oss << context << " (HRESULT 0x" << std::hex << std::setw(8) << std::setfill('0')
        << static_cast<std::uint32_t>(hr) << ")";
    return oss.str();
}

inline bool createWicFactory(ComPtr<IWICImagingFactory>& outFactory, std::string& outError) {
    const HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_IWICImagingFactory,
        reinterpret_cast<void**>(outFactory.put()));
    if (FAILED(hr) || !outFactory) {
        outError = formatHResult("CoCreateInstance(IWICImagingFactory) failed",
                                 FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    return true;
}

inline bool openJpegFrameWic(IWICImagingFactory* factory,
                             const fs::path& path,
                             ComPtr<IWICBitmapFrameDecode>& outFrame,
                             std::uint32_t& outWidth,
                             std::uint32_t& outHeight,
                             std::string& outError) {
    outWidth = 0u;
    outHeight = 0u;
    if (!factory || path.empty()) {
        outError = "invalid WIC factory or empty image path";
        return false;
    }

    std::error_code ec;
    const fs::file_status st = fs::symlink_status(path, ec);
    if (ec || fs::is_symlink(st) || !fs::is_regular_file(st)) {
        outError = "external JPEG path does not exist, is a symlink, or is not a regular file";
        return false;
    }

    ComPtr<IWICStream> stream;
    HRESULT hr = factory->CreateStream(stream.put());
    if (FAILED(hr) || !stream) {
        outError = formatHResult("WIC CreateStream failed", FAILED(hr) ? hr : E_FAIL);
        return false;
    }

    const std::wstring widePath = path.wstring();
    hr = stream->InitializeFromFilename(widePath.c_str(), GENERIC_READ);
    if (FAILED(hr)) {
        outError = formatHResult("WIC InitializeFromFilename failed", hr);
        return false;
    }

    STATSTG stat{};
    hr = stream->Stat(&stat, STATFLAG_NONAME);
    if (FAILED(hr)) {
        outError = formatHResult("WIC stream Stat failed", hr);
        return false;
    }
    if (stat.cbSize.QuadPart == 0u || stat.cbSize.QuadPart > kMaxExternalImageFileBytes) {
        outError = "external JPEG file is empty or exceeds size limit";
        return false;
    }

    ComPtr<IWICBitmapDecoder> decoder;
    hr = factory->CreateDecoder(GUID_ContainerFormatJpeg, nullptr, decoder.put());
    if (FAILED(hr) || !decoder) {
        outError = formatHResult("WIC CreateDecoder(JPEG) failed", FAILED(hr) ? hr : E_FAIL);
        return false;
    }
    hr = decoder->Initialize(stream.get(), WICDecodeMetadataCacheOnDemand);
    if (FAILED(hr)) {
        outError = formatHResult("WIC JPEG decoder Initialize failed", hr);
        return false;
    }

    UINT frameCount = 0u;
    hr = decoder->GetFrameCount(&frameCount);
    if (FAILED(hr) || frameCount == 0u) {
        outError = FAILED(hr) ? formatHResult("WIC GetFrameCount failed", hr)
                              : std::string("external JPEG contains no frames");
        return false;
    }

    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0u, frame.put());
    if (FAILED(hr) || !frame) {
        outError = formatHResult("WIC GetFrame(0) failed", FAILED(hr) ? hr : E_FAIL);
        return false;
    }

    UINT w = 0u;
    UINT h = 0u;
    hr = frame->GetSize(&w, &h);
    if (FAILED(hr)) {
        outError = formatHResult("WIC GetSize failed", hr);
        return false;
    }
    if (w == 0u || h == 0u ||
        w > kMaxTextureUploadDimension || h > kMaxTextureUploadDimension) {
        outError = "external JPEG dimensions are zero or exceed upload limit";
        return false;
    }

    const std::uint64_t rgbaBytes =
        static_cast<std::uint64_t>(w) * static_cast<std::uint64_t>(h) * 4u;
    if (rgbaBytes > static_cast<std::uint64_t>((std::numeric_limits<UINT>::max)()) ||
        rgbaBytes > static_cast<std::uint64_t>(kMaxTextureUploadTotalBytes)) {
        outError = "external JPEG decoded RGBA buffer exceeds limit";
        return false;
    }

    outWidth = static_cast<std::uint32_t>(w);
    outHeight = static_cast<std::uint32_t>(h);
    outFrame = std::move(frame);
    return true;
}

inline bool convertFrameToBgra32(IWICImagingFactory* factory,
                                 IWICBitmapFrameDecode* frame,
                                 const WICPixelFormatGUID& srcFormat,
                                 std::uint32_t width,
                                 std::uint32_t height,
                                 std::vector<std::uint8_t>& outBgra,
                                 std::string& outError) {
    ComPtr<IWICFormatConverter> converter;
    HRESULT hr = factory->CreateFormatConverter(converter.put());
    if (FAILED(hr) || !converter) {
        outError = formatHResult("WIC CreateFormatConverter failed", FAILED(hr) ? hr : E_FAIL);
        return false;
    }

    BOOL canConvert = FALSE;
    hr = converter->CanConvert(srcFormat, GUID_WICPixelFormat32bppBGRA, &canConvert);
    if (FAILED(hr) || !canConvert) {
        outError = FAILED(hr) ? formatHResult("WIC CanConvert(32bppBGRA) failed", hr)
                              : std::string("WIC cannot convert JPEG pixel format to 32bppBGRA");
        return false;
    }

    hr = converter->Initialize(
        frame,
        GUID_WICPixelFormat32bppBGRA,
        WICBitmapDitherTypeNone,
        nullptr,
        0.0,
        WICBitmapPaletteTypeCustom);
    if (FAILED(hr)) {
        outError = formatHResult("WIC format converter Initialize failed", hr);
        return false;
    }

    const std::size_t stride = static_cast<std::size_t>(width) * 4u;
    const std::size_t totalBytes = stride * static_cast<std::size_t>(height);
    outBgra.resize(totalBytes);
    hr = converter->CopyPixels(
        nullptr,
        static_cast<UINT>(stride),
        static_cast<UINT>(totalBytes),
        outBgra.data());
    if (FAILED(hr)) {
        outError = formatHResult("WIC CopyPixels(32bppBGRA) failed", hr);
        return false;
    }
    return true;
}

#endif // PP_EXTERNAL_IMAGES_HAS_WIC

} // namespace external_images
} // namespace detail

// Recursively enumerates regular non-symlink .jpg/.jpeg files under an explicit private
// staging root (preserving Home/... relative paths), never following symlinks or reading
// outside the root.
inline ExternalImageCorpus scanExternalImageFolder(const fs::path& imagesRoot) {
    std::error_code ec;
    const fs::file_status rootStatus = fs::symlink_status(imagesRoot, ec);
    require(!ec && !fs::is_symlink(rootStatus) && fs::is_directory(rootStatus),
            "external image directory does not exist, is a symlink, or is not a directory");

    struct DirFrame {
        fs::path absPath;
        std::string relDir;
        std::string normRelDir;
        std::size_t depth = 0u;
    };
    struct DiscoveredImage {
        fs::path path;
        std::string relPath;
        std::string normRelPath;
        std::string normDir;
        std::string filename;
        std::string normFilename;
        std::string normStem;
    };

    ExternalImageCorpus corpus{};
    corpus.rootPath = imagesRoot;

    std::vector<DirFrame> stack;
    stack.push_back(DirFrame{imagesRoot, {}, {}, 0u});
    std::vector<DiscoveredImage> discovered;

    while (!stack.empty()) {
        DirFrame cur = std::move(stack.back());
        stack.pop_back();
        ++corpus.directoriesVisited;

        std::error_code iterEc;
        for (const auto& entry : fs::directory_iterator(cur.absPath, iterEc)) {
            require(!iterEc, "failed while enumerating external image directory");
            std::error_code entryEc;
            const fs::file_status st = fs::symlink_status(entry.path(), entryEc);
            if (entryEc) {
                continue;
            }
            if (fs::is_symlink(st)) {
                ++corpus.skippedSymlinks;
                continue;
            }

            const std::string leaf = entry.path().filename().string();
            if (!detail::external_images::isSafePathSegment(leaf)) {
                ++corpus.skippedUnsafePaths;
                continue;
            }
            const std::string lowerLeaf = detail::external_images::toLowerAscii(leaf);
            const std::string childRel = cur.relDir.empty() ? leaf : (cur.relDir + "/" + leaf);
            const std::string childNormRel =
                cur.normRelDir.empty() ? lowerLeaf : (cur.normRelDir + "/" + lowerLeaf);

            if (fs::is_directory(st)) {
                if (cur.depth >= kMaxExternalImageDirDepth) {
                    ++corpus.skippedUnsafePaths;
                    continue;
                }
                stack.push_back(DirFrame{entry.path(), childRel, childNormRel, cur.depth + 1u});
                continue;
            }
            if (!fs::is_regular_file(st)) {
                continue;
            }

            const std::optional<std::string> stem =
                detail::external_images::stripJpegExtensionLower(lowerLeaf);
            if (!stem.has_value() || stem->empty()) {
                ++corpus.skippedNonJpeg;
                continue;
            }

            discovered.push_back(DiscoveredImage{
                entry.path(),
                childRel,
                childNormRel,
                cur.normRelDir,
                leaf,
                lowerLeaf,
                *stem,
            });
        }
        require(!iterEc, "failed to finish enumerating external image directory");
    }

    std::sort(discovered.begin(), discovered.end(),
              [](const DiscoveredImage& a, const DiscoveredImage& b) {
                  if (a.normRelPath != b.normRelPath) {
                      return a.normRelPath < b.normRelPath;
                  }
                  return a.relPath < b.relPath;
              });

    corpus.entries.reserve(discovered.size());
    for (std::size_t i = 0u; i < discovered.size(); ++i) {
        const auto& d = discovered[i];
        const std::uint32_t imageId = static_cast<std::uint32_t>(i + 1u);
        const std::size_t idx = corpus.entries.size();

        corpus.idToEntry.emplace(imageId, idx);
        corpus.relPathMap.emplace(d.normRelPath, idx);
        corpus.filenameMap[d.normFilename].push_back(idx);
        corpus.stemMap[d.normStem].push_back(idx);
        corpus.dirAndStemMap[{d.normDir, d.normStem}].push_back(idx);

        corpus.entries.push_back(ExternalImageEntry{
            imageId,
            d.path,
            d.relPath,
            d.normRelPath,
            d.normDir,
            d.filename,
            d.normFilename,
            d.normStem,
            false,
        });
    }

    for (ExternalImageEntry& entry : corpus.entries) {
        bool isAlpha = detail::external_images::isAlphaCompanionStem(entry.normalizedStem);
        if (!isAlpha && detail::external_images::isShortAlphaSuffixStem(entry.normalizedStem)) {
            const std::string baseStem =
                entry.normalizedStem.substr(0u, entry.normalizedStem.size() - 2u);
            const bool hasSameDirBase =
                corpus.dirAndStemMap.find({entry.normalizedDir, baseStem}) !=
                corpus.dirAndStemMap.end();
            const bool hasOwnExplicitAlpha =
                corpus.dirAndStemMap.find({entry.normalizedDir, entry.normalizedStem + "_alpha"}) !=
                    corpus.dirAndStemMap.end() ||
                corpus.dirAndStemMap.find({entry.normalizedDir, entry.normalizedStem + "_mask"}) !=
                    corpus.dirAndStemMap.end();
            isAlpha = hasSameDirBase && !hasOwnExplicitAlpha;
        }
        entry.isAlphaCompanion = isAlpha;
        if (isAlpha) {
            ++corpus.alphaCompanionCount;
        } else {
            ++corpus.rgbCandidateCount;
        }
    }

    return corpus;
}

// Safely matches a 4x4 Externalized STEX label to its unique RGB JPEG and optional same-directory
// alpha companion strictly against enumerated ExternalImageCorpus entries:
//   - Standard layout: <stem>.jpg (RGB) + same-directory <stem>_alpha.jpg or <stem>_mask.jpg
//     (and same-directory <stem>_a.jpg when alpha is required or explicitly hinted and no
//     _alpha/_mask companion exists).
//   - Evidenced dinosaur *_a.stx layout (Home/models/animals/<base>.jpg + <base>_a.jpg): for an
//     alpha-bearing <base>_a.stx stub, <base>_a.jpg is the grayscale alpha mask and same-directory
//     <base>.jpg is the RGB diffuse texture.
//   - Explicit ExternRGBMIP-0 missing-RGB fallback (low-level opt-in): strictly when normal
//     exact-stem lookup finds no candidates, an explicit safe JPEG filename or relative path in
//     rgbTagHint (e.g. "Triceratops_eggs.jpg" from 0288-eggs.stx) may bind a unique
//     non-alpha-companion corpus entry (never overriding an existing exact stem, never bypassing
//     RGB ambiguity, and never guessing unreferenced stems such as egg.jpg). Higher-level callers
//     (placed models, sky) must independently corroborate rgbTagHint via
//     corroborateExternRgbHintWithSiblingStex before opting in.
// Never guesses species or fuzzy-matches stems, never pairs across directories, and fails closed on
// any RGB or alpha companion ambiguity (or missing required alpha companion). Optional alphaTagHint
// (e.g. STEX ExternAlphaMIP-0) is used strictly to disambiguate multiple same-directory candidates
// and never binds unrelated files.
inline ExternalImageMatchResult resolveExternalImagesForStex(
    const ExternalImageCorpus& corpus,
    std::string_view stxLabel,
    bool stexHasAlphaMask,
    bool alphaCompanionRequired,
    std::string_view rawRefHint = {},
    std::string_view alphaTagHint = {},
    std::string_view rgbTagHint = {}) {
    ExternalImageMatchResult out{};

    const std::optional<std::string> stxStem =
        detail::external_images::extractSafeLowerStexStem(stxLabel);
    if (!stxStem.has_value() || stxStem->empty()) {
        out.status = ExternalImageMatchStatus::MissingRgb;
        out.detail = "invalid or unsafe STX label for external JPEG lookup";
        return out;
    }

    bool isShortAlphaStex = detail::external_images::isShortAlphaSuffixStem(*stxStem);
    bool usedExternRgbFallback = false;
    std::size_t chosenStemIdx = 0u;

    auto stemIt = corpus.stemMap.find(*stxStem);
    if (stemIt == corpus.stemMap.end() || stemIt->second.empty()) {
        // Handle stock filename space/underscore discrepancies such as
        // tranquilizer_pistol.stx <-> "tranquilizer pistol.jpg".
        std::string altStem = *stxStem;
        for (char& ch : altStem) {
            if (ch == '_') ch = ' ';
        }
        if (altStem != *stxStem) {
            stemIt = corpus.stemMap.find(altStem);
        }
        if (stemIt == corpus.stemMap.end() || stemIt->second.empty()) {
            altStem = *stxStem;
            for (char& ch : altStem) {
                if (ch == ' ') ch = '_';
            }
            if (altStem != *stxStem) {
                stemIt = corpus.stemMap.find(altStem);
            }
        }
    }
    if (stemIt == corpus.stemMap.end() || stemIt->second.empty()) {
        if (rgbTagHint.empty()) {
            out.status = ExternalImageMatchStatus::MissingRgb;
            out.detail = "no external JPEG matched STX stem \"" + *stxStem + "\"";
            return out;
        }

        const std::optional<detail::external_images::SafeExternRgbHint> parsedRgbHint =
            detail::external_images::parseSafeExternRgbHint(rgbTagHint);
        if (!parsedRgbHint.has_value()) {
            out.status = ExternalImageMatchStatus::MissingRgb;
            out.detail = "no external JPEG matched STX stem \"" + *stxStem +
                         "\"; invalid or unsafe ExternRGBMIP-0 fallback hint";
            return out;
        }

        const auto fallbackIt = corpus.stemMap.find(parsedRgbHint->lowerStem);
        if (fallbackIt == corpus.stemMap.end() || fallbackIt->second.empty()) {
            out.status = ExternalImageMatchStatus::MissingRgb;
            out.detail = "no external JPEG matched STX stem \"" + *stxStem +
                         "\" or ExternRGBMIP-0 fallback \"" + parsedRgbHint->lowerFilename + "\"";
            return out;
        }

        std::vector<std::size_t> fallbackCandidates;
        if (parsedRgbHint->lowerRelStem.has_value()) {
            for (std::size_t idx : fallbackIt->second) {
                const std::string entryRelStem =
                    detail::external_images::entryNormalizedRelStem(corpus.entries[idx]);
                if (detail::external_images::relStemMatchesSuffixBoundary(
                        entryRelStem, *parsedRgbHint->lowerRelStem)) {
                    fallbackCandidates.push_back(idx);
                }
            }
            if (fallbackCandidates.empty()) {
                out.status = ExternalImageMatchStatus::MissingRgb;
                out.detail = "no external JPEG matched ExternRGBMIP-0 relative path fallback \"" +
                             *parsedRgbHint->lowerRelStem + "\"";
                return out;
            }
        } else {
            fallbackCandidates = fallbackIt->second;
        }

        if (fallbackCandidates.size() > 1u) {
            out.status = ExternalImageMatchStatus::AmbiguousRgb;
            out.detail = "ambiguous ExternRGBMIP-0 RGB JPEG fallback for stem \"" +
                         parsedRgbHint->lowerStem + "\" (" +
                         detail::external_images::summarizeCandidatePaths(
                             corpus, fallbackCandidates) +
                         ")";
            return out;
        }

        const ExternalImageEntry& fallbackEntry = corpus.entries[fallbackCandidates[0]];
        if (fallbackEntry.normalizedFilename != parsedRgbHint->lowerFilename) {
            out.status = ExternalImageMatchStatus::MissingRgb;
            out.detail = "ExternRGBMIP-0 fallback filename \"" + parsedRgbHint->lowerFilename +
                         "\" did not match corpus entry \"" + fallbackEntry.relativePath + "\"";
            return out;
        }
        if (fallbackEntry.isAlphaCompanion) {
            out.status = ExternalImageMatchStatus::MissingRgb;
            out.detail = "ExternRGBMIP-0 fallback \"" + fallbackEntry.relativePath +
                         "\" is classified as an alpha companion and cannot bind as RGB";
            return out;
        }

        chosenStemIdx = fallbackCandidates[0];
        isShortAlphaStex = false;
        usedExternRgbFallback = true;
    } else {
        const std::vector<std::size_t>& candidates = stemIt->second;
        if (candidates.size() == 1u) {
            chosenStemIdx = candidates[0];
        } else {
            const std::optional<std::string> hintRelStem =
                detail::external_images::extractSafeRelPathStemHint(rawRefHint);
            std::vector<std::size_t> active;
            if (hintRelStem.has_value()) {
                for (std::size_t idx : candidates) {
                    const std::string entryRelStem =
                        detail::external_images::entryNormalizedRelStem(corpus.entries[idx]);
                    if (detail::external_images::relStemMatchesSuffixBoundary(
                            entryRelStem, *hintRelStem)) {
                        active.push_back(idx);
                    }
                }
            } else {
                active = candidates;
            }

            if (active.size() == 1u) {
                chosenStemIdx = active[0];
            } else {
                bool handledShortAlphaDup = false;
                if (stexHasAlphaMask && isShortAlphaStex && active.size() > 1u) {
                    const std::string& sharedDir = corpus.entries[active[0]].normalizedDir;
                    bool allSameDir = true;
                    for (std::size_t i = 1u; i < active.size(); ++i) {
                        if (corpus.entries[active[i]].normalizedDir != sharedDir) {
                            allSameDir = false;
                            break;
                        }
                    }
                    if (allSameDir) {
                        const std::string baseStem = stxStem->substr(0u, stxStem->size() - 2u);
                        const bool hasSameDirBase =
                            corpus.dirAndStemMap.find({sharedDir, baseStem}) !=
                            corpus.dirAndStemMap.end();
                        const bool hasOwnExplicitAlpha =
                            corpus.dirAndStemMap.find({sharedDir, *stxStem + "_alpha"}) !=
                                corpus.dirAndStemMap.end() ||
                            corpus.dirAndStemMap.find({sharedDir, *stxStem + "_mask"}) !=
                                corpus.dirAndStemMap.end();
                        if (hasSameDirBase && !hasOwnExplicitAlpha) {
                            handledShortAlphaDup = true;
                            const std::optional<std::size_t> narrowedAlpha =
                                detail::external_images::disambiguateAlphaCandidateByTag(
                                    corpus, active, alphaTagHint);
                            if (narrowedAlpha.has_value()) {
                                chosenStemIdx = *narrowedAlpha;
                            } else {
                                out.status = ExternalImageMatchStatus::AmbiguousAlphaCompanion;
                                out.detail = "ambiguous same-directory alpha companion (" +
                                             detail::external_images::summarizeCandidatePaths(
                                                 corpus, active) +
                                             ")";
                                return out;
                            }
                        }
                    }
                }
                if (!handledShortAlphaDup) {
                    out.status = ExternalImageMatchStatus::AmbiguousRgb;
                    out.detail = "ambiguous RGB JPEG match for stem \"" + *stxStem + "\" (" +
                                 detail::external_images::summarizeCandidatePaths(
                                     corpus, candidates) +
                                 ")";
                    return out;
                }
            }
        }
    }

    const ExternalImageEntry& matchedEntry = corpus.entries[chosenStemIdx];
    if (!stexHasAlphaMask) {
        out.rgbImageId = matchedEntry.imageId;
        out.rgbPath = matchedEntry.filePath;
        out.rgbRelativePath = matchedEntry.relativePath;
        out.status = ExternalImageMatchStatus::BoundRgbOnly;
        if (usedExternRgbFallback) {
            out.detail = "bound via explicit ExternRGBMIP-0 fallback \"" +
                         matchedEntry.relativePath + "\"";
        }
        return out;
    }

    const std::string alphaStem = matchedEntry.normalizedStem + "_alpha";
    const std::string maskStem = matchedEntry.normalizedStem + "_mask";
    std::vector<std::size_t> directAlphaCandidates;
    if (const auto it = corpus.dirAndStemMap.find({matchedEntry.normalizedDir, alphaStem});
        it != corpus.dirAndStemMap.end()) {
        directAlphaCandidates.insert(
            directAlphaCandidates.end(), it->second.begin(), it->second.end());
    }
    if (const auto it = corpus.dirAndStemMap.find({matchedEntry.normalizedDir, maskStem});
        it != corpus.dirAndStemMap.end()) {
        directAlphaCandidates.insert(
            directAlphaCandidates.end(), it->second.begin(), it->second.end());
    }

    std::vector<std::size_t> baseRgbCandidates;
    std::string baseStem;
    if (isShortAlphaStex) {
        baseStem = matchedEntry.normalizedStem.substr(0u, matchedEntry.normalizedStem.size() - 2u);
        if (const auto it = corpus.dirAndStemMap.find({matchedEntry.normalizedDir, baseStem});
            it != corpus.dirAndStemMap.end()) {
            baseRgbCandidates.insert(
                baseRgbCandidates.end(), it->second.begin(), it->second.end());
        }
    }

    auto bindPair = [&](const ExternalImageEntry& rgbEntry,
                        const ExternalImageEntry& alphaEntry) -> ExternalImageMatchResult {
        out.rgbImageId = rgbEntry.imageId;
        out.rgbPath = rgbEntry.filePath;
        out.rgbRelativePath = rgbEntry.relativePath;
        out.alphaImageId = alphaEntry.imageId;
        out.alphaPath = alphaEntry.filePath;
        out.alphaRelativePath = alphaEntry.relativePath;
        out.status = ExternalImageMatchStatus::BoundRgbAndAlpha;
        if (usedExternRgbFallback) {
            out.detail = "bound RGB via explicit ExternRGBMIP-0 fallback \"" +
                         rgbEntry.relativePath + "\" with same-directory alpha companion";
        }
        return out;
    };

    if (isShortAlphaStex && !baseRgbCandidates.empty()) {
        if (directAlphaCandidates.empty()) {
            if (baseRgbCandidates.size() != 1u) {
                out.status = ExternalImageMatchStatus::AmbiguousRgb;
                out.detail = "ambiguous same-directory base RGB JPEG for alpha stem \"" +
                             matchedEntry.normalizedStem + "\" (" +
                             detail::external_images::summarizeCandidatePaths(
                                 corpus, baseRgbCandidates) +
                             ")";
                return out;
            }
            return bindPair(corpus.entries[baseRgbCandidates[0]], matchedEntry);
        }

        // Both interpretations exist in the same directory:
        //   (1) rgb = <base>_a + alpha = <base>_a_{alpha,mask}
        //   (2) rgb = <base>   + alpha = <base>_a
        // Fail closed unless alphaTagHint uniquely selects one companion.
        std::vector<std::size_t> combinedAlphaCandidates = directAlphaCandidates;
        combinedAlphaCandidates.push_back(chosenStemIdx);
        const std::optional<std::size_t> chosenAlpha =
            detail::external_images::disambiguateAlphaCandidateByTag(
                corpus, combinedAlphaCandidates, alphaTagHint);
        if (!chosenAlpha.has_value()) {
            out.status = ExternalImageMatchStatus::AmbiguousAlphaCompanion;
            out.detail = "ambiguous same-directory alpha companion (" +
                         detail::external_images::summarizeCandidatePaths(
                             corpus, combinedAlphaCandidates) +
                         ")";
            return out;
        }
        if (*chosenAlpha == chosenStemIdx) {
            if (baseRgbCandidates.size() != 1u) {
                out.status = ExternalImageMatchStatus::AmbiguousRgb;
                out.detail = "ambiguous same-directory base RGB JPEG for alpha stem \"" +
                             matchedEntry.normalizedStem + "\" (" +
                             detail::external_images::summarizeCandidatePaths(
                                 corpus, baseRgbCandidates) +
                             ")";
                return out;
            }
            return bindPair(corpus.entries[baseRgbCandidates[0]], matchedEntry);
        }
        return bindPair(matchedEntry, corpus.entries[*chosenAlpha]);
    }

    std::vector<std::size_t> alphaCandidates = std::move(directAlphaCandidates);
    if (!isShortAlphaStex) {
        const std::string shortAlphaStem = matchedEntry.normalizedStem + "_a";
        if (const auto it = corpus.dirAndStemMap.find({matchedEntry.normalizedDir, shortAlphaStem});
            it != corpus.dirAndStemMap.end() && !it->second.empty()) {
            const bool hintNamesShortAlpha =
                detail::external_images::alphaTagHintMatchesStem(alphaTagHint, shortAlphaStem);
            if ((alphaCandidates.empty() && (alphaCompanionRequired || hintNamesShortAlpha)) ||
                (!alphaCandidates.empty() && hintNamesShortAlpha)) {
                alphaCandidates.insert(alphaCandidates.end(), it->second.begin(), it->second.end());
            }
        }
    }

    if (alphaCandidates.empty()) {
        if (alphaCompanionRequired) {
            out.status = ExternalImageMatchStatus::MissingAlphaCompanion;
            if (isShortAlphaStex) {
                out.detail = "missing required same-directory alpha companion \"" + alphaStem +
                             ".jpg\"/\"" + maskStem + ".jpg\" or base RGB \"" + baseStem +
                             ".jpg\" next to \"" + matchedEntry.relativePath + "\"";
            } else {
                out.detail = "missing required same-directory alpha companion \"" + alphaStem +
                             ".jpg\" or \"" + maskStem + ".jpg\" next to \"" +
                             matchedEntry.relativePath + "\"";
            }
            return out;
        }
        out.rgbImageId = matchedEntry.imageId;
        out.rgbPath = matchedEntry.filePath;
        out.rgbRelativePath = matchedEntry.relativePath;
        out.status = ExternalImageMatchStatus::BoundRgbOnly;
        out.detail = usedExternRgbFallback
            ? ("opaque alpha-format STEX without _alpha/_mask companion; bound RGB JPEG via "
               "explicit ExternRGBMIP-0 fallback \"" +
               matchedEntry.relativePath + "\" with alpha=255")
            : std::string(
                  "opaque alpha-format STEX without _alpha/_mask companion; bound RGB JPEG with "
                  "alpha=255");
        return out;
    }

    std::size_t chosenAlphaIdx = 0u;
    if (alphaCandidates.size() == 1u) {
        chosenAlphaIdx = alphaCandidates[0];
    } else {
        const std::optional<std::size_t> narrowed =
            detail::external_images::disambiguateAlphaCandidateByTag(
                corpus, alphaCandidates, alphaTagHint);
        if (narrowed.has_value()) {
            chosenAlphaIdx = *narrowed;
        } else {
            out.status = ExternalImageMatchStatus::AmbiguousAlphaCompanion;
            out.detail = "ambiguous same-directory alpha companion (" +
                         detail::external_images::summarizeCandidatePaths(corpus, alphaCandidates) +
                         ")";
            return out;
        }
    }

    return bindPair(matchedEntry, corpus.entries[chosenAlphaIdx]);
}

// Independently corroborates an authoring STEX ExternRGBMIP-0 tag before higher-level
// placed-model or sky call sites opt into resolveExternalImagesForStex's rgbTagHint fallback.
// Returns rawRgbTagHint only when:
//   1. origStxLabel has a safe stem that is absent from externalImages.stemMap.
//   2. rawRgbTagHint parses strictly in memory (via parseSafeExternRgbHint; never forming
//      arbitrary filesystem paths) to a safe JPEG target whose stem differs from origStxLabel.
//   3. The enumerated STX corpus contains exactly one sibling .stx entry matching the declared
//      target (and relative suffix boundary when both carry directory segments), distinct from
//      the original entry.
//   4. That unique sibling STEX file on disk is a regular non-symlink file byte-identical to
//      origStexBytes.
// Otherwise returns empty string_view so callers fail closed without redirecting by authoring
// tag alone.
template <class StxCorpusT>
inline std::string_view corroborateExternRgbHintWithSiblingStex(
    const ExternalImageCorpus& externalImages,
    const StxCorpusT& stxCorpus,
    std::uint32_t origAssetId,
    const fs::path& origFilePath,
    std::string_view origStxLabel,
    const std::vector<std::uint8_t>& origStexBytes,
    std::string_view rawRgbTagHint) {
    if (rawRgbTagHint.empty() || origStexBytes.empty()) {
        return {};
    }

    const std::optional<std::string> origStem =
        detail::external_images::extractSafeLowerStexStem(origStxLabel);
    if (!origStem.has_value() || origStem->empty()) {
        return {};
    }

    // Exact-stem lookup in externalImages always takes precedence (including AmbiguousRgb);
    // never corroborate or fall back when the original stem already has corpus candidates.
    if (const auto stemIt = externalImages.stemMap.find(*origStem);
        stemIt != externalImages.stemMap.end() && !stemIt->second.empty()) {
        return {};
    }

    const std::optional<detail::external_images::SafeExternRgbHint> parsedRgbHint =
        detail::external_images::parseSafeExternRgbHint(rawRgbTagHint);
    if (!parsedRgbHint.has_value() || parsedRgbHint->lowerStem.empty()) {
        return {};
    }
    if (parsedRgbHint->lowerStem == *origStem) {
        return {};
    }

    const std::string targetStxFilename = parsedRgbHint->lowerStem + ".stx";
    std::size_t matchedEntryIdx = 0u;
    std::size_t matchCount = 0u;
    for (std::size_t i = 0u; i < stxCorpus.entries.size(); ++i) {
        const auto& entry = stxCorpus.entries[i];
        const std::optional<std::string> entryFilename =
            detail::external_images::extractSafeLowerFilename(entry.indexLabel);
        if (!entryFilename.has_value() || *entryFilename != targetStxFilename) {
            continue;
        }
        if (parsedRgbHint->lowerRelStem.has_value() &&
            entry.indexLabel.find_first_of("/\\") != std::string::npos) {
            const std::optional<std::string> entryRelStem =
                detail::external_images::extractSafeRelPathStemHint(entry.indexLabel);
            if (!entryRelStem.has_value() ||
                !detail::external_images::relStemMatchesSuffixBoundary(
                    *entryRelStem, *parsedRgbHint->lowerRelStem)) {
                continue;
            }
        }
        matchedEntryIdx = i;
        ++matchCount;
        if (matchCount > 1u) {
            return {};
        }
    }

    if (matchCount != 1u) {
        return {};
    }

    const auto& sibling = stxCorpus.entries[matchedEntryIdx];
    if (sibling.assetId == origAssetId ||
        sibling.filePath.empty() ||
        sibling.filePath == origFilePath) {
        return {};
    }

    if (!detail::external_images::isRegularFileByteIdentical(sibling.filePath, origStexBytes)) {
        return {};
    }

    return rawRgbTagHint;
}

// Dilates RGB from opaque/visible neighbors into transparent pixels (alpha <= alphaThreshold)
// without altering any pixel's alpha byte or any pixel with alpha > alphaThreshold.
// Prevents dark JPEG background fringes during bilinear filtering and mip downsampling.
inline void bleedTransparentRgbEdges(std::vector<std::uint8_t>& rgba,
                                     std::uint32_t width,
                                     std::uint32_t height,
                                     std::uint8_t alphaThreshold = kDefaultCutoutBleedAlphaThreshold,
                                     std::uint32_t passes = kDefaultCutoutBleedPasses) {
    if (width == 0u || height == 0u || passes == 0u) {
        return;
    }
    const std::size_t pixelCount = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    if (rgba.size() != pixelCount * 4u) {
        return;
    }

    std::vector<std::uint8_t> valid(pixelCount, 0u);
    std::size_t validCount = 0u;
    for (std::size_t i = 0u; i < pixelCount; ++i) {
        if (rgba[i * 4u + 3u] > alphaThreshold) {
            valid[i] = 1u;
            ++validCount;
        }
    }
    if (validCount == 0u || validCount == pixelCount) {
        return;
    }

    std::vector<std::uint8_t> srcRgba;
    std::vector<std::uint8_t> srcValid;
    for (std::uint32_t pass = 0u; pass < passes; ++pass) {
        srcRgba = rgba;
        srcValid = valid;
        std::size_t filledThisPass = 0u;

        for (std::uint32_t y = 0u; y < height; ++y) {
            for (std::uint32_t x = 0u; x < width; ++x) {
                const std::size_t idx =
                    static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                    static_cast<std::size_t>(x);
                if (srcValid[idx] != 0u) {
                    continue;
                }

                std::uint64_t sumR = 0u;
                std::uint64_t sumG = 0u;
                std::uint64_t sumB = 0u;
                std::uint64_t sumW = 0u;
                for (int dy = -1; dy <= 1; ++dy) {
                    const int ny = static_cast<int>(y) + dy;
                    if (ny < 0 || ny >= static_cast<int>(height)) {
                        continue;
                    }
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) {
                            continue;
                        }
                        const int nx = static_cast<int>(x) + dx;
                        if (nx < 0 || nx >= static_cast<int>(width)) {
                            continue;
                        }
                        const std::size_t nIdx =
                            static_cast<std::size_t>(ny) * static_cast<std::size_t>(width) +
                            static_cast<std::size_t>(nx);
                        if (srcValid[nIdx] == 0u) {
                            continue;
                        }
                        const std::size_t np = nIdx * 4u;
                        const std::uint64_t w =
                            (srcRgba[np + 3u] > 0u) ? static_cast<std::uint64_t>(srcRgba[np + 3u]) : 1u;
                        sumR += static_cast<std::uint64_t>(srcRgba[np + 0u]) * w;
                        sumG += static_cast<std::uint64_t>(srcRgba[np + 1u]) * w;
                        sumB += static_cast<std::uint64_t>(srcRgba[np + 2u]) * w;
                        sumW += w;
                    }
                }

                if (sumW > 0u) {
                    const std::size_t dst = idx * 4u;
                    rgba[dst + 0u] = static_cast<std::uint8_t>((sumR + sumW / 2u) / sumW);
                    rgba[dst + 1u] = static_cast<std::uint8_t>((sumG + sumW / 2u) / sumW);
                    rgba[dst + 2u] = static_cast<std::uint8_t>((sumB + sumW / 2u) / sumW);
                    // Preserve original alpha byte untouched.
                    valid[idx] = 1u;
                    ++filledThisPass;
                }
            }
        }

        if (filledThisPass == 0u) {
            break;
        }
    }
}

// Builds a validated full-mip-chain TextureUploadPlan from decoded base RGBA8 pixels.
// Uses alpha-weighted RGB downsampling for alpha-bearing textures and histogram-based
// Castano alpha-coverage preservation for AlphaTest cutout textures so distant foliage
// preserves needle density instead of thinning out or collapsing.
inline TextureUploadPlan buildExternalImageUploadPlanFromRgba(
    std::uint32_t width,
    std::uint32_t height,
    std::vector<std::uint8_t> baseRgba,
    const ExternalMipGenOptions& opts) {
    require(width > 0u && height > 0u &&
                width <= kMaxTextureUploadDimension && height <= kMaxTextureUploadDimension,
            "external image dimensions out of bounds");
    const std::size_t basePixels =
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    require(baseRgba.size() == basePixels * 4u,
            "external image base RGBA buffer size mismatch");

    const float clampedAlphaRef =
        (opts.cutoutAlphaReference > 0.f)
            ? ((opts.cutoutAlphaReference < 1.f) ? opts.cutoutAlphaReference : 1.f)
            : 0.f;
    const float thresholdByte = clampedAlphaRef * 255.f;
    std::uint8_t preferredBleedThreshold = opts.bleedAlphaThreshold;
    if (opts.hasAlpha &&
        opts.preserveCutoutCoverage &&
        opts.bleedAlphaThreshold == kDefaultCutoutBleedAlphaThreshold &&
        thresholdByte > 0.f &&
        thresholdByte < 255.f) {
        const long passingAlpha = static_cast<long>(std::ceil(static_cast<double>(thresholdByte)));
        preferredBleedThreshold =
            (passingAlpha <= 1L)
                ? 0u
                : ((passingAlpha >= 255L) ? 254u : static_cast<std::uint8_t>(passingAlpha - 1L));
    }
    auto resolveMipBleedThreshold =
        [](const std::vector<std::uint8_t>& rgba,
           std::size_t pixelCount,
           std::uint8_t preferred,
           std::uint8_t fallback) noexcept -> std::uint8_t {
        if (preferred == 0u) {
            return 0u;
        }
        for (std::size_t i = 0u; i < pixelCount; ++i) {
            if (rgba[i * 4u + 3u] > preferred) {
                return preferred;
            }
        }
        if (fallback > 0u && fallback < preferred) {
            for (std::size_t i = 0u; i < pixelCount; ++i) {
                if (rgba[i * 4u + 3u] > fallback) {
                    return fallback;
                }
            }
        }
        return 0u;
    };

    if (opts.hasAlpha) {
        if (opts.bleedPasses > 0u) {
            const std::uint8_t baseBleedThreshold = resolveMipBleedThreshold(
                baseRgba, basePixels, preferredBleedThreshold, opts.bleedAlphaThreshold);
            bleedTransparentRgbEdges(
                baseRgba, width, height, baseBleedThreshold, opts.bleedPasses);
        }
    } else {
        for (std::size_t p = 3u; p < baseRgba.size(); p += 4u) {
            baseRgba[p] = 255u;
        }
    }

    std::size_t basePassedCount = 0u;
    if (opts.hasAlpha && opts.preserveCutoutCoverage) {
        for (std::size_t i = 0u; i < basePixels; ++i) {
            if (static_cast<float>(baseRgba[i * 4u + 3u]) >= thresholdByte) {
                ++basePassedCount;
            }
        }
    }
    const bool preserveCoverage =
        opts.hasAlpha &&
        opts.preserveCutoutCoverage &&
        basePassedCount > 0u &&
        basePassedCount < basePixels &&
        thresholdByte > 0.f &&
        thresholdByte < 255.f;
    const double targetCoverage =
        preserveCoverage
            ? (static_cast<double>(basePassedCount) / static_cast<double>(basePixels))
            : 0.0;

    const std::uint32_t totalLevels =
        (std::min)(maxTextureMipLevels(width, height), kMaxTextureUploadLevels);
    require(totalLevels >= 1u, "external image mip count invalid");

    TextureUploadPlan plan{};
    plan.width = width;
    plan.height = height;
    plan.sourceFormat = opts.hasAlpha ? StexFormat::Rgba8888 : StexFormat::Rgb888;
    plan.alphaSemantics = opts.hasAlpha ? StexAlphaSemantics::MaskByte8888 : StexAlphaSemantics::Opaque;
    plan.mipPolicy = (totalLevels > 1u) ? TextureMipPolicy::DeclaredLevels : TextureMipPolicy::BaseOnly;
    plan.levels.reserve(totalLevels);

    TextureUploadLevel mip0{};
    mip0.level = 0u;
    mip0.width = width;
    mip0.height = height;
    mip0.rowPitch = width * 4u;
    mip0.slicePitch = mip0.rowPitch * height;
    mip0.rgba = std::move(baseRgba);
    plan.levels.push_back(std::move(mip0));

    for (std::uint32_t level = 1u; level < totalLevels; ++level) {
        const TextureUploadLevel& prev = plan.levels[level - 1u];
        const auto [nextW, nextH] = nextTextureMipDimensions(prev.width, prev.height);
        require(nextW > 0u && nextH > 0u, "invalid next external mip dimensions");

        const std::size_t nextPixels =
            static_cast<std::size_t>(nextW) * static_cast<std::size_t>(nextH);
        TextureUploadLevel next{};
        next.level = level;
        next.width = nextW;
        next.height = nextH;
        next.rowPitch = nextW * 4u;
        next.slicePitch = next.rowPitch * nextH;
        next.rgba.resize(nextPixels * 4u);

        const std::uint32_t srcW = prev.width;
        const std::uint32_t srcH = prev.height;
        const std::vector<std::uint8_t>& src = prev.rgba;

        for (std::uint32_t dy = 0u; dy < nextH; ++dy) {
            const std::uint32_t sy0 = (srcH == 1u) ? 0u : (dy * 2u);
            const std::uint32_t sy1 =
                (srcH == 1u) ? 1u : ((dy + 1u == nextH) ? srcH : (std::min)(srcH, sy0 + 2u));

            for (std::uint32_t dx = 0u; dx < nextW; ++dx) {
                const std::uint32_t sx0 = (srcW == 1u) ? 0u : (dx * 2u);
                const std::uint32_t sx1 =
                    (srcW == 1u) ? 1u : ((dx + 1u == nextW) ? srcW : (std::min)(srcW, sx0 + 2u));

                std::uint64_t sumRawR = 0u;
                std::uint64_t sumRawG = 0u;
                std::uint64_t sumRawB = 0u;
                std::uint64_t sumWeightedR = 0u;
                std::uint64_t sumWeightedG = 0u;
                std::uint64_t sumWeightedB = 0u;
                std::uint64_t sumA = 0u;
                std::uint64_t count = 0u;

                for (std::uint32_t sy = sy0; sy < sy1; ++sy) {
                    const std::size_t rowBase =
                        static_cast<std::size_t>(sy) * static_cast<std::size_t>(srcW);
                    for (std::uint32_t sx = sx0; sx < sx1; ++sx) {
                        const std::size_t sp = (rowBase + static_cast<std::size_t>(sx)) * 4u;
                        const std::uint64_t r = src[sp + 0u];
                        const std::uint64_t g = src[sp + 1u];
                        const std::uint64_t b = src[sp + 2u];
                        const std::uint64_t a = src[sp + 3u];
                        sumRawR += r;
                        sumRawG += g;
                        sumRawB += b;
                        if (opts.hasAlpha) {
                            sumWeightedR += r * a;
                            sumWeightedG += g * a;
                            sumWeightedB += b * a;
                            sumA += a;
                        }
                        ++count;
                    }
                }

                const std::size_t dp =
                    (static_cast<std::size_t>(dy) * static_cast<std::size_t>(nextW) +
                     static_cast<std::size_t>(dx)) *
                    4u;
                if (!opts.hasAlpha) {
                    next.rgba[dp + 0u] = static_cast<std::uint8_t>((sumRawR + count / 2u) / count);
                    next.rgba[dp + 1u] = static_cast<std::uint8_t>((sumRawG + count / 2u) / count);
                    next.rgba[dp + 2u] = static_cast<std::uint8_t>((sumRawB + count / 2u) / count);
                    next.rgba[dp + 3u] = 255u;
                } else {
                    if (sumA > 0u) {
                        next.rgba[dp + 0u] =
                            static_cast<std::uint8_t>((sumWeightedR + sumA / 2u) / sumA);
                        next.rgba[dp + 1u] =
                            static_cast<std::uint8_t>((sumWeightedG + sumA / 2u) / sumA);
                        next.rgba[dp + 2u] =
                            static_cast<std::uint8_t>((sumWeightedB + sumA / 2u) / sumA);
                    } else {
                        next.rgba[dp + 0u] =
                            static_cast<std::uint8_t>((sumRawR + count / 2u) / count);
                        next.rgba[dp + 1u] =
                            static_cast<std::uint8_t>((sumRawG + count / 2u) / count);
                        next.rgba[dp + 2u] =
                            static_cast<std::uint8_t>((sumRawB + count / 2u) / count);
                    }
                    next.rgba[dp + 3u] = static_cast<std::uint8_t>((sumA + count / 2u) / count);
                }
            }
        }

        if (preserveCoverage && nextPixels >= 4u) {
            std::array<std::uint32_t, 256> hist{};
            for (std::size_t i = 0u; i < nextPixels; ++i) {
                ++hist[next.rgba[i * 4u + 3u]];
            }

            auto evalCoverage = [&](float scale) noexcept -> double {
                std::uint64_t passed = 0u;
                for (std::uint32_t v = 1u; v < 256u; ++v) {
                    if (hist[v] == 0u) {
                        continue;
                    }
                    const float scaled =
                        (std::min)(255.f, std::floor(static_cast<float>(v) * scale + 0.5f));
                    if (scaled >= thresholdByte) {
                        passed += hist[v];
                    }
                }
                return static_cast<double>(passed) / static_cast<double>(nextPixels);
            };

            float lo = 0.5f;
            float hi = 4.0f;
            for (int iter = 0; iter < 16; ++iter) {
                const float mid = 0.5f * (lo + hi);
                if (evalCoverage(mid) < targetCoverage) {
                    lo = mid;
                } else {
                    hi = mid;
                }
            }

            float bestScale = 1.0f;
            double bestErr = std::abs(evalCoverage(1.0f) - targetCoverage);
            for (float cand : {lo, hi}) {
                const double err = std::abs(evalCoverage(cand) - targetCoverage);
                if (err + 1e-9 < bestErr) {
                    bestErr = err;
                    bestScale = cand;
                }
            }

            if (std::abs(bestScale - 1.0f) > 1e-3f) {
                std::array<std::uint8_t, 256> lut{};
                lut[0] = 0u;
                for (std::uint32_t v = 1u; v < 256u; ++v) {
                    const long iv = std::lround(static_cast<float>(v) * bestScale);
                    if (iv <= 0L) {
                        lut[v] = 0u;
                    } else if (iv >= 255L) {
                        lut[v] = 255u;
                    } else {
                        lut[v] = static_cast<std::uint8_t>(iv);
                    }
                }
                for (std::size_t i = 0u; i < nextPixels; ++i) {
                    next.rgba[i * 4u + 3u] = lut[next.rgba[i * 4u + 3u]];
                }
            }
        }

        if (opts.hasAlpha && opts.bleedPasses > 0u && (nextW > 1u || nextH > 1u)) {
            const std::uint8_t mipBleedThreshold = resolveMipBleedThreshold(
                next.rgba, nextPixels, preferredBleedThreshold, opts.bleedAlphaThreshold);
            const std::uint32_t mipBleedPasses = (std::min)(opts.bleedPasses, std::uint32_t{2u});
            bleedTransparentRgbEdges(next.rgba, nextW, nextH, mipBleedThreshold, mipBleedPasses);
        }

        plan.levels.push_back(std::move(next));
    }

    validateTextureUploadPlan(plan);
    return plan;
}

#if defined(PP_EXTERNAL_IMAGES_HAS_WIC)

class WicImageDecoderSession {
public:
    WicImageDecoderSession() {
        if (!com_.usable()) {
            error_ = detail::external_images::formatHResult("CoInitializeEx failed", com_.hr);
            return;
        }
        if (detail::external_images::createWicFactory(factory_, error_)) {
            ok_ = true;
        }
    }

    bool ok() const noexcept { return ok_ && static_cast<bool>(factory_); }
    IWICImagingFactory* factory() const noexcept { return factory_.get(); }
    const std::string& error() const noexcept { return error_; }

private:
    detail::external_images::WicComScope com_;
    detail::external_images::ComPtr<IWICImagingFactory> factory_;
    bool ok_ = false;
    std::string error_;
};

inline bool decodeExternalRgbJpegWic(const fs::path& path,
                                     std::uint32_t& outWidth,
                                     std::uint32_t& outHeight,
                                     std::vector<std::uint8_t>& outRgba,
                                     std::string* outError = nullptr,
                                     IWICImagingFactory* sharedFactory = nullptr) {
    outWidth = 0u;
    outHeight = 0u;
    outRgba.clear();
    if (outError) {
        outError->clear();
    }

    std::string err;
    std::optional<WicImageDecoderSession> localSession;
    IWICImagingFactory* factory = sharedFactory;
    if (!factory) {
        localSession.emplace();
        if (!localSession->ok()) {
            if (outError) {
                *outError = localSession->error();
            }
            return false;
        }
        factory = localSession->factory();
    }

    detail::external_images::ComPtr<IWICBitmapFrameDecode> frame;
    std::uint32_t w = 0u;
    std::uint32_t h = 0u;
    if (!detail::external_images::openJpegFrameWic(factory, path, frame, w, h, err)) {
        if (outError) {
            *outError = std::move(err);
        }
        return false;
    }

    WICPixelFormatGUID srcFormat{};
    HRESULT hr = frame->GetPixelFormat(&srcFormat);
    if (FAILED(hr)) {
        if (outError) {
            *outError = detail::external_images::formatHResult("WIC GetPixelFormat failed", hr);
        }
        return false;
    }

    const std::size_t pixelCount = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    outRgba.resize(pixelCount * 4u);

    if (IsEqualGUID(srcFormat, GUID_WICPixelFormat24bppBGR)) {
        const std::size_t stride = static_cast<std::size_t>(w) * 3u;
        const std::size_t totalBytes = stride * static_cast<std::size_t>(h);
        std::vector<std::uint8_t> bgr(totalBytes);
        hr = frame->CopyPixels(
            nullptr, static_cast<UINT>(stride), static_cast<UINT>(totalBytes), bgr.data());
        if (FAILED(hr)) {
            if (outError) {
                *outError =
                    detail::external_images::formatHResult("WIC CopyPixels(24bppBGR) failed", hr);
            }
            return false;
        }
        for (std::size_t i = 0u; i < pixelCount; ++i) {
            outRgba[i * 4u + 0u] = bgr[i * 3u + 2u];
            outRgba[i * 4u + 1u] = bgr[i * 3u + 1u];
            outRgba[i * 4u + 2u] = bgr[i * 3u + 0u];
            outRgba[i * 4u + 3u] = 255u;
        }
    } else if (IsEqualGUID(srcFormat, GUID_WICPixelFormat24bppRGB)) {
        const std::size_t stride = static_cast<std::size_t>(w) * 3u;
        const std::size_t totalBytes = stride * static_cast<std::size_t>(h);
        std::vector<std::uint8_t> rgb(totalBytes);
        hr = frame->CopyPixels(
            nullptr, static_cast<UINT>(stride), static_cast<UINT>(totalBytes), rgb.data());
        if (FAILED(hr)) {
            if (outError) {
                *outError =
                    detail::external_images::formatHResult("WIC CopyPixels(24bppRGB) failed", hr);
            }
            return false;
        }
        for (std::size_t i = 0u; i < pixelCount; ++i) {
            outRgba[i * 4u + 0u] = rgb[i * 3u + 0u];
            outRgba[i * 4u + 1u] = rgb[i * 3u + 1u];
            outRgba[i * 4u + 2u] = rgb[i * 3u + 2u];
            outRgba[i * 4u + 3u] = 255u;
        }
    } else if (IsEqualGUID(srcFormat, GUID_WICPixelFormat8bppGray)) {
        const std::size_t stride = static_cast<std::size_t>(w);
        const std::size_t totalBytes = stride * static_cast<std::size_t>(h);
        std::vector<std::uint8_t> gray(totalBytes);
        hr = frame->CopyPixels(
            nullptr, static_cast<UINT>(stride), static_cast<UINT>(totalBytes), gray.data());
        if (FAILED(hr)) {
            if (outError) {
                *outError =
                    detail::external_images::formatHResult("WIC CopyPixels(8bppGray) failed", hr);
            }
            return false;
        }
        for (std::size_t i = 0u; i < pixelCount; ++i) {
            const std::uint8_t v = gray[i];
            outRgba[i * 4u + 0u] = v;
            outRgba[i * 4u + 1u] = v;
            outRgba[i * 4u + 2u] = v;
            outRgba[i * 4u + 3u] = 255u;
        }
    } else if (IsEqualGUID(srcFormat, GUID_WICPixelFormat32bppRGBA)) {
        const std::size_t stride = static_cast<std::size_t>(w) * 4u;
        const std::size_t totalBytes = stride * static_cast<std::size_t>(h);
        hr = frame->CopyPixels(
            nullptr, static_cast<UINT>(stride), static_cast<UINT>(totalBytes), outRgba.data());
        if (FAILED(hr)) {
            if (outError) {
                *outError =
                    detail::external_images::formatHResult("WIC CopyPixels(32bppRGBA) failed", hr);
            }
            return false;
        }
        for (std::size_t i = 0u; i < pixelCount; ++i) {
            outRgba[i * 4u + 3u] = 255u;
        }
    } else {
        std::vector<std::uint8_t> bgra;
        if (!detail::external_images::convertFrameToBgra32(
                factory, frame.get(), srcFormat, w, h, bgra, err)) {
            if (outError) {
                *outError = std::move(err);
            }
            return false;
        }
        for (std::size_t i = 0u; i < pixelCount; ++i) {
            outRgba[i * 4u + 0u] = bgra[i * 4u + 2u];
            outRgba[i * 4u + 1u] = bgra[i * 4u + 1u];
            outRgba[i * 4u + 2u] = bgra[i * 4u + 0u];
            outRgba[i * 4u + 3u] = 255u;
        }
    }

    outWidth = w;
    outHeight = h;
    return true;
}

// Decodes a companion _alpha.jpg or _mask.jpg mask via WIC into raw 8-bit [0..255] bytes without
// invoking WIC's gamma-distorting RGB-to-Gray conversion.
inline bool decodeExternalAlphaJpegWic(const fs::path& path,
                                       std::uint32_t& outWidth,
                                       std::uint32_t& outHeight,
                                       std::vector<std::uint8_t>& outAlpha,
                                       std::string* outError = nullptr,
                                       IWICImagingFactory* sharedFactory = nullptr) {
    outWidth = 0u;
    outHeight = 0u;
    outAlpha.clear();
    if (outError) {
        outError->clear();
    }

    std::string err;
    std::optional<WicImageDecoderSession> localSession;
    IWICImagingFactory* factory = sharedFactory;
    if (!factory) {
        localSession.emplace();
        if (!localSession->ok()) {
            if (outError) {
                *outError = localSession->error();
            }
            return false;
        }
        factory = localSession->factory();
    }

    detail::external_images::ComPtr<IWICBitmapFrameDecode> frame;
    std::uint32_t w = 0u;
    std::uint32_t h = 0u;
    if (!detail::external_images::openJpegFrameWic(factory, path, frame, w, h, err)) {
        if (outError) {
            *outError = std::move(err);
        }
        return false;
    }

    WICPixelFormatGUID srcFormat{};
    HRESULT hr = frame->GetPixelFormat(&srcFormat);
    if (FAILED(hr)) {
        if (outError) {
            *outError = detail::external_images::formatHResult("WIC GetPixelFormat failed", hr);
        }
        return false;
    }

    const std::size_t pixelCount = static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
    outAlpha.resize(pixelCount);

    if (IsEqualGUID(srcFormat, GUID_WICPixelFormat8bppGray)) {
        hr = frame->CopyPixels(
            nullptr, static_cast<UINT>(w), static_cast<UINT>(pixelCount), outAlpha.data());
        if (FAILED(hr)) {
            if (outError) {
                *outError = detail::external_images::formatHResult(
                    "WIC CopyPixels(alpha 8bppGray) failed", hr);
            }
            return false;
        }
    } else if (IsEqualGUID(srcFormat, GUID_WICPixelFormat24bppBGR)) {
        const std::size_t stride = static_cast<std::size_t>(w) * 3u;
        const std::size_t totalBytes = stride * static_cast<std::size_t>(h);
        std::vector<std::uint8_t> bgr(totalBytes);
        hr = frame->CopyPixels(
            nullptr, static_cast<UINT>(stride), static_cast<UINT>(totalBytes), bgr.data());
        if (FAILED(hr)) {
            if (outError) {
                *outError = detail::external_images::formatHResult(
                    "WIC CopyPixels(alpha 24bppBGR) failed", hr);
            }
            return false;
        }
        for (std::size_t i = 0u; i < pixelCount; ++i) {
            const std::uint32_t b = bgr[i * 3u + 0u];
            const std::uint32_t g = bgr[i * 3u + 1u];
            const std::uint32_t r = bgr[i * 3u + 2u];
            outAlpha[i] = static_cast<std::uint8_t>((77u * r + 150u * g + 29u * b + 128u) >> 8u);
        }
    } else if (IsEqualGUID(srcFormat, GUID_WICPixelFormat24bppRGB)) {
        const std::size_t stride = static_cast<std::size_t>(w) * 3u;
        const std::size_t totalBytes = stride * static_cast<std::size_t>(h);
        std::vector<std::uint8_t> rgb(totalBytes);
        hr = frame->CopyPixels(
            nullptr, static_cast<UINT>(stride), static_cast<UINT>(totalBytes), rgb.data());
        if (FAILED(hr)) {
            if (outError) {
                *outError = detail::external_images::formatHResult(
                    "WIC CopyPixels(alpha 24bppRGB) failed", hr);
            }
            return false;
        }
        for (std::size_t i = 0u; i < pixelCount; ++i) {
            const std::uint32_t r = rgb[i * 3u + 0u];
            const std::uint32_t g = rgb[i * 3u + 1u];
            const std::uint32_t b = rgb[i * 3u + 2u];
            outAlpha[i] = static_cast<std::uint8_t>((77u * r + 150u * g + 29u * b + 128u) >> 8u);
        }
    } else {
        std::vector<std::uint8_t> bgra;
        if (!detail::external_images::convertFrameToBgra32(
                factory, frame.get(), srcFormat, w, h, bgra, err)) {
            if (outError) {
                *outError = std::move(err);
            }
            return false;
        }
        for (std::size_t i = 0u; i < pixelCount; ++i) {
            const std::uint32_t b = bgra[i * 4u + 0u];
            const std::uint32_t g = bgra[i * 4u + 1u];
            const std::uint32_t r = bgra[i * 4u + 2u];
            outAlpha[i] = static_cast<std::uint8_t>((77u * r + 150u * g + 29u * b + 128u) >> 8u);
        }
    }

    outWidth = w;
    outHeight = h;
    return true;
}

inline std::vector<std::uint8_t> resampleAlphaBilinear(
    const std::vector<std::uint8_t>& src,
    std::uint32_t srcW,
    std::uint32_t srcH,
    std::uint32_t dstW,
    std::uint32_t dstH) {
    std::vector<std::uint8_t> dst(static_cast<std::size_t>(dstW) * static_cast<std::size_t>(dstH), 255u);
    if (srcW == 0u || srcH == 0u || dstW == 0u || dstH == 0u || src.empty()) {
        return dst;
    }
    const double scaleX = static_cast<double>(srcW) / static_cast<double>(dstW);
    const double scaleY = static_cast<double>(srcH) / static_cast<double>(dstH);
    for (std::uint32_t y = 0u; y < dstH; ++y) {
        const double sy = (static_cast<double>(y) + 0.5) * scaleY - 0.5;
        const double syClamped = std::max(0.0, std::min(static_cast<double>(srcH - 1u), sy));
        const std::uint32_t y0 = static_cast<std::uint32_t>(std::floor(syClamped));
        const std::uint32_t y1 = std::min(y0 + 1u, srcH - 1u);
        const double fy = syClamped - static_cast<double>(y0);
        for (std::uint32_t x = 0u; x < dstW; ++x) {
            const double sx = (static_cast<double>(x) + 0.5) * scaleX - 0.5;
            const double sxClamped = std::max(0.0, std::min(static_cast<double>(srcW - 1u), sx));
            const std::uint32_t x0 = static_cast<std::uint32_t>(std::floor(sxClamped));
            const std::uint32_t x1 = std::min(x0 + 1u, srcW - 1u);
            const double fx = sxClamped - static_cast<double>(x0);
            const double a00 = static_cast<double>(src[static_cast<std::size_t>(y0) * srcW + x0]);
            const double a10 = static_cast<double>(src[static_cast<std::size_t>(y0) * srcW + x1]);
            const double a01 = static_cast<double>(src[static_cast<std::size_t>(y1) * srcW + x0]);
            const double a11 = static_cast<double>(src[static_cast<std::size_t>(y1) * srcW + x1]);
            const double top = a00 + (a10 - a00) * fx;
            const double bot = a01 + (a11 - a01) * fx;
            const double val = top + (bot - top) * fy;
            const int rounded = static_cast<int>(std::lround(val));
            dst[static_cast<std::size_t>(y) * dstW + x] =
                static_cast<std::uint8_t>(std::clamp(rounded, 0, 255));
        }
    }
    return dst;
}

inline bool tryBuildExternalImageUploadPlanWic(const fs::path& rgbPath,
                                               const fs::path* alphaPath,
                                               const ExternalMipGenOptions& opts,
                                               TextureUploadPlan& outPlan,
                                               std::string* outError = nullptr,
                                               IWICImagingFactory* sharedFactory = nullptr) {
    if (outError) {
        outError->clear();
    }
    try {
        std::uint32_t w = 0u;
        std::uint32_t h = 0u;
        std::vector<std::uint8_t> rgba;
        std::string err;
        if (!decodeExternalRgbJpegWic(rgbPath, w, h, rgba, &err, sharedFactory)) {
            if (outError) {
                *outError = "RGB JPEG decode failed: " + err;
            }
            return false;
        }

        ExternalMipGenOptions effectiveOpts = opts;
        if (alphaPath != nullptr && !alphaPath->empty()) {
            std::uint32_t aw = 0u;
            std::uint32_t ah = 0u;
            std::vector<std::uint8_t> alphaBytes;
            if (!decodeExternalAlphaJpegWic(*alphaPath, aw, ah, alphaBytes, &err, sharedFactory)) {
                if (outError) {
                    *outError = "alpha JPEG decode failed: " + err;
                }
                return false;
            }
            if (aw != w || ah != h) {
                // Keep full-resolution uprez RGB intact when a companion alpha mask is lower-res.
                alphaBytes = resampleAlphaBilinear(alphaBytes, aw, ah, w, h);
            }
            const std::size_t pixelCount =
                static_cast<std::size_t>(w) * static_cast<std::size_t>(h);
            for (std::size_t i = 0u; i < pixelCount; ++i) {
                rgba[i * 4u + 3u] = alphaBytes[i];
            }
            effectiveOpts.hasAlpha = true;
        } else {
            effectiveOpts.hasAlpha = false;
            effectiveOpts.preserveCutoutCoverage = false;
        }

        outPlan = buildExternalImageUploadPlanFromRgba(w, h, std::move(rgba), effectiveOpts);
        return true;
    } catch (const std::exception& ex) {
        if (outError) {
            *outError = ex.what();
        }
        return false;
    }
}

#endif // PP_EXTERNAL_IMAGES_HAS_WIC

} // namespace pp
