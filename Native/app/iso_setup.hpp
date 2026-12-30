#pragma once

// Portable ISO9660 + Joliet reader and RecompLauncher game-data prepare helper.
//
// Supports three player-supplied source formats without mounting the disc,
// running Autorun/InstallShield, or requiring dgVoodoo:
//   1. An .iso image (ISO9660 with Joliet SVD preferred for long/mixed-case names)
//      containing /Setup/* (e.g., Primal-Prey-V100.iso, volume PRIMAL_V100).
//   2. A mounted or extracted ISO folder containing /Setup/Home or /Setup/PrimalPrey.exe.
//   3. An already-installed game folder containing Home alongside PrimalPrey.exe
//      (or Dino.cat).
//
// Security & safety guarantees:
//   - Source path is strictly read-only and never modified.
//   - /Crack/ and any path traversal segments ("..", absolute paths, colons, NUL)
//     are strictly rejected.
//   - destRoot is rejected if it equals or lies inside a folder sourcePath.
//   - Optional uprezOverlayDir is applied after base extraction so full-resolution
//     uprez assets remain intact.

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace pp::app::iso_setup {

inline constexpr std::uint32_t kDefaultIsoBlockSize = 2048u;
inline constexpr std::uint32_t kVolumeDescriptorStartSector = 16u;
inline constexpr std::uint32_t kMaxVolumeDescriptors = 64u;
inline constexpr int kMaxIsoRecursionDepth = 32;
inline constexpr std::uint32_t kMaxDirectoryBytes = 16u * 1024u * 1024u;
inline constexpr std::size_t kCopyChunkBytes = 64u * 1024u;

namespace detail {

inline char toLowerAscii(char c) noexcept {
    if (c >= 'A' && c <= 'Z') {
        return static_cast<char>(c - 'A' + 'a');
    }
    return c;
}

inline std::string toLowerCopy(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(toLowerAscii(c));
    }
    return out;
}

inline bool iequalsAscii(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (toLowerAscii(a[i]) != toLowerAscii(b[i])) return false;
    }
    return true;
}

inline std::string trimAsciiSpaces(std::string_view s) {
    std::size_t b = 0;
    while (b < s.size() && (s[b] == ' ' || s[b] == '\t' || s[b] == '\r' || s[b] == '\n' || s[b] == '\0')) {
        ++b;
    }
    std::size_t e = s.size();
    while (e > b && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r' || s[e - 1] == '\n' || s[e - 1] == '\0')) {
        --e;
    }
    return std::string(s.substr(b, e - b));
}

inline std::uint16_t readLe16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(p[0]) |
           static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8);
}

inline std::uint32_t readLe32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

inline void appendUtf8(std::string& out, std::uint32_t cp) {
    if (cp <= 0x7Fu) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FFu) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0xFFFFu) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else {
        out.push_back('?');
    }
}

inline std::string decodeUtf16Be(const std::uint8_t* data, std::size_t byteLen) {
    std::string out;
    out.reserve(byteLen);
    std::size_t i = 0;
    while (i + 1 < byteLen) {
        const std::uint16_t w1 =
            static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[i]) << 8) | data[i + 1]);
        i += 2;
        if (w1 >= 0xD800u && w1 <= 0xDBFFu && i + 1 < byteLen) {
            const std::uint16_t w2 =
                static_cast<std::uint16_t>((static_cast<std::uint16_t>(data[i]) << 8) | data[i + 1]);
            if (w2 >= 0xDC00u && w2 <= 0xDFFFu) {
                i += 2;
                const std::uint32_t cp =
                    0x10000u + ((static_cast<std::uint32_t>(w1 - 0xD800u) << 10) |
                                static_cast<std::uint32_t>(w2 - 0xDC00u));
                appendUtf8(out, cp);
                continue;
            }
        }
        if (w1 >= 0xD800u && w1 <= 0xDFFFu) {
            out.push_back('?');
            continue;
        }
        appendUtf8(out, w1);
    }
    return out;
}

inline std::string decodeLatin1(const std::uint8_t* data, std::size_t byteLen) {
    std::string out;
    out.reserve(byteLen);
    for (std::size_t i = 0; i < byteLen; ++i) {
        appendUtf8(out, data[i]);
    }
    return out;
}

inline bool isJolietEscapeSequence(const std::uint8_t* esc) noexcept {
    // ISO/IEC 9660 + Joliet UCS-2 Levels 1, 2, 3.
    return esc[0] == 0x25u && esc[1] == 0x2Fu &&
           (esc[2] == 0x40u || esc[2] == 0x43u || esc[2] == 0x45u);
}

inline std::string stripIsoVersionSuffix(std::string name, bool isDir, bool isJoliet) {
    const std::size_t semi = name.rfind(';');
    if (semi != std::string::npos && semi + 1 < name.size()) {
        bool allDigits = true;
        for (std::size_t i = semi + 1; i < name.size(); ++i) {
            if (!std::isdigit(static_cast<unsigned char>(name[i]))) {
                allDigits = false;
                break;
            }
        }
        if (allDigits) {
            name.resize(semi);
        }
    }
    if (!isDir && !isJoliet && !name.empty() && name.back() == '.') {
        name.pop_back();
    }
    return name;
}

inline bool isSafePathSegment(std::string_view seg) noexcept {
    if (seg.empty() || seg == "." || seg == "..") return false;
    // Windows silently strips trailing spaces and dots on file/dir creation,
    // which can alias filenames or bypass isCrackPath (e.g. "Crack." / "Crack ").
    if (seg.back() == ' ' || seg.back() == '.') return false;
    for (unsigned char c : seg) {
        if (c < 0x20u || c == '/' || c == '\\' || c == ':' || c == '\0' ||
            c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') {
            return false;
        }
    }
    return true;
}

inline bool isSafeRelativePath(std::string_view rel) noexcept {
    if (rel.empty()) return false;
    if (rel.front() == '/' || rel.front() == '\\') return false;
    std::size_t start = 0;
    while (start < rel.size()) {
        std::size_t slash = rel.find_first_of("/\\", start);
        const std::size_t end = (slash == std::string_view::npos) ? rel.size() : slash;
        if (!isSafePathSegment(rel.substr(start, end - start))) {
            return false;
        }
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    return true;
}

inline bool isCrackPath(std::string_view normalizedPath) noexcept {
    std::size_t start = 0;
    while (start < normalizedPath.size()) {
        while (start < normalizedPath.size() &&
               (normalizedPath[start] == '/' || normalizedPath[start] == '\\')) {
            ++start;
        }
        if (start >= normalizedPath.size()) break;
        const std::size_t slash = normalizedPath.find_first_of("/\\", start);
        const std::size_t end =
            (slash == std::string_view::npos) ? normalizedPath.size() : slash;
        if (iequalsAscii(normalizedPath.substr(start, end - start), "crack")) {
            return true;
        }
        if (slash == std::string_view::npos) break;
        start = slash + 1;
    }
    return false;
}

inline bool findChildCaseInsensitive(const std::filesystem::path& dir,
                                     std::string_view targetName,
                                     std::filesystem::path& outPath,
                                     bool wantDir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec) || ec) return false;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) return false;
        const std::string name = entry.path().filename().u8string();
        if (!iequalsAscii(name, targetName)) continue;
        std::error_code typeEc;
        const bool isDir = entry.is_directory(typeEc);
        const bool isFile = entry.is_regular_file(typeEc);
        if (typeEc) continue;
        if ((wantDir && isDir) || (!wantDir && isFile)) {
            outPath = entry.path();
            return true;
        }
    }
    return false;
}

inline bool hasIsoMagicAtSector16(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open()) return false;
    std::array<char, 6> hdr{};
    for (std::uint32_t i = 0; i < kMaxVolumeDescriptors; ++i) {
        const std::uint64_t off =
            static_cast<std::uint64_t>(kVolumeDescriptorStartSector + i) * kDefaultIsoBlockSize;
        in.seekg(static_cast<std::streamoff>(off), std::ios::beg);
        if (!in.good()) return false;
        if (!in.read(hdr.data(), static_cast<std::streamsize>(hdr.size()))) return false;
        if (hdr[1] != 'C' || hdr[2] != 'D' || hdr[3] != '0' || hdr[4] != '0' || hdr[5] != '1') {
            return false;
        }
        const unsigned char type = static_cast<unsigned char>(hdr[0]);
        if (type == 1u) {
            return true;
        }
        if (type == 2u) {
            std::array<std::uint8_t, 3> esc{};
            in.seekg(static_cast<std::streamoff>(off + 88u), std::ios::beg);
            if (!in.good()) return false;
            if (!in.read(reinterpret_cast<char*>(esc.data()), static_cast<std::streamsize>(esc.size()))) {
                return false;
            }
            if (isJolietEscapeSequence(esc.data())) {
                return true;
            }
        }
        if (type == 255u) {
            return false;
        }
    }
    return false;
}

inline void stripTrailingSlashesKeepRoot(std::string& p) noexcept {
    while (p.size() > 1u && p.back() == '/') {
        if (p.size() == 3u && p[1] == ':' && std::isalpha(static_cast<unsigned char>(p[0]))) {
            break;
        }
        p.pop_back();
    }
}

inline bool pathIsEqualOrInside(const std::filesystem::path& candidate,
                                const std::filesystem::path& base) {
    std::error_code ec1, ec2;
    const auto cNorm = std::filesystem::weakly_canonical(candidate, ec1);
    const auto bNorm = std::filesystem::weakly_canonical(base, ec2);
    if (ec1 || ec2) return false;
    std::string cStr = toLowerCopy(cNorm.generic_u8string());
    std::string bStr = toLowerCopy(bNorm.generic_u8string());
    stripTrailingSlashesKeepRoot(cStr);
    stripTrailingSlashesKeepRoot(bStr);
    if (cStr == bStr) return true;
    if (cStr.size() > bStr.size() && cStr.compare(0, bStr.size(), bStr) == 0) {
        return bStr.back() == '/' || cStr[bStr.size()] == '/';
    }
    return false;
}

inline void clearReadOnlyPermission(const std::filesystem::path& path) noexcept {
    std::error_code ec;
    const auto status = std::filesystem::status(path, ec);
    if (ec || !std::filesystem::exists(status)) return;
    const auto perms = status.permissions();
    const auto writable = perms | std::filesystem::perms::owner_write;
    if (writable != perms) {
        std::filesystem::permissions(path, writable, std::filesystem::perm_options::replace, ec);
    }
}

}  // namespace detail

struct IsoEntry {
    std::string path;            // Leading '/' normalized path, e.g. "/Setup/Home/maps/..."
    std::uint32_t extentLba = 0; // Logical block address of extent start
    std::uint32_t sizeBytes = 0; // File or directory size in bytes
    bool isDirectory = false;
};

class IsoImage {
public:
    bool open(const std::filesystem::path& isoPath, std::string* errorOut = nullptr) {
        close();
        std::error_code ec;
        if (!std::filesystem::is_regular_file(isoPath, ec) || ec) {
            setError(errorOut, "ISO path is not a readable regular file.");
            return false;
        }
        const std::uintmax_t sz = std::filesystem::file_size(isoPath, ec);
        if (ec || sz < static_cast<std::uintmax_t>(kVolumeDescriptorStartSector + 1u) *
                           kDefaultIsoBlockSize) {
            setError(errorOut, "ISO file is too small or unreadable.");
            return false;
        }
        fileSize_ = static_cast<std::uint64_t>(sz);
        isoPath_ = isoPath;
        stream_.open(isoPath, std::ios::binary);
        if (!stream_.is_open()) {
            setError(errorOut, "Failed to open ISO file for reading.");
            close();
            return false;
        }

        bool hasPvd = false;
        bool hasJoliet = false;
        std::array<std::uint8_t, kDefaultIsoBlockSize> pvd{};
        std::array<std::uint8_t, kDefaultIsoBlockSize> jolietSvd{};
        std::array<std::uint8_t, kDefaultIsoBlockSize> sector{};

        for (std::uint32_t i = 0; i < kMaxVolumeDescriptors; ++i) {
            const std::uint64_t offset =
                static_cast<std::uint64_t>(kVolumeDescriptorStartSector + i) * kDefaultIsoBlockSize;
            if (offset + kDefaultIsoBlockSize > fileSize_) {
                setError(errorOut, "Unexpected EOF while reading ISO volume descriptors.");
                close();
                return false;
            }
            if (!readExact(offset, sector.data(), sector.size())) {
                setError(errorOut, "I/O error while reading ISO volume descriptor.");
                close();
                return false;
            }
            if (sector[1] != 'C' || sector[2] != 'D' || sector[3] != '0' ||
                sector[4] != '0' || sector[5] != '1') {
                setError(errorOut, "Invalid ISO9660 signature (expected CD001).");
                close();
                return false;
            }
            const std::uint8_t vdType = sector[0];
            if (vdType == 255u) {
                break;
            }
            if (vdType == 1u && !hasPvd) {
                pvd = sector;
                hasPvd = true;
            } else if (vdType == 2u && !hasJoliet && detail::isJolietEscapeSequence(&sector[88])) {
                jolietSvd = sector;
                hasJoliet = true;
            }
        }

        if (!hasPvd && !hasJoliet) {
            setError(errorOut, "No ISO9660 Primary or Joliet Volume Descriptor found.");
            close();
            return false;
        }

        usedJoliet_ = hasJoliet;
        const auto& activeVd = hasJoliet ? jolietSvd : pvd;
        if (hasJoliet) {
            volumeId_ = detail::trimAsciiSpaces(detail::decodeUtf16Be(&activeVd[40], 32));
        } else {
            volumeId_ = detail::trimAsciiSpaces(detail::decodeLatin1(&activeVd[40], 32));
        }

        const std::uint16_t rawBlockSize = detail::readLe16(&activeVd[128]);
        if (rawBlockSize != kDefaultIsoBlockSize) {
            setError(errorOut, "Unsupported ISO logical block size (expected 2048).");
            close();
            return false;
        }
        blockSize_ = rawBlockSize;

        const std::uint8_t rootRecLen = activeVd[156];
        if (rootRecLen < 34u) {
            setError(errorOut, "Invalid ISO root directory record length.");
            close();
            return false;
        }
        const std::uint32_t rootLba = detail::readLe32(&activeVd[156 + 2]);
        const std::uint32_t rootSize = detail::readLe32(&activeVd[156 + 10]);

        std::unordered_set<std::uint32_t> visitedDirs;
        if (!readDirectory("", rootLba, rootSize, 0, visitedDirs, errorOut)) {
            close();
            return false;
        }
        return true;
    }

    void close() noexcept {
        if (stream_.is_open()) {
            stream_.close();
        }
        isoPath_.clear();
        fileSize_ = 0;
        blockSize_ = kDefaultIsoBlockSize;
        usedJoliet_ = false;
        volumeId_.clear();
        entries_.clear();
    }

    bool isOpen() const noexcept { return stream_.is_open(); }
    const std::string& volumeId() const noexcept { return volumeId_; }
    bool usesJoliet() const noexcept { return usedJoliet_; }
    std::uint32_t blockSize() const noexcept { return blockSize_; }
    const std::vector<IsoEntry>& entries() const noexcept { return entries_; }

    const IsoEntry* findEntry(std::string_view path) const noexcept {
        for (const auto& e : entries_) {
            if (detail::iequalsAscii(e.path, path)) {
                return &e;
            }
        }
        return nullptr;
    }

    bool readFile(const IsoEntry& entry,
                  std::vector<std::uint8_t>& outBytes,
                  std::string* errorOut = nullptr) const {
        outBytes.clear();
        if (!isOpen() || entry.isDirectory) {
            setError(errorOut, "ISO entry is not a readable file.");
            return false;
        }
        const std::uint64_t offset =
            static_cast<std::uint64_t>(entry.extentLba) * blockSize_;
        if (offset > fileSize_ || static_cast<std::uint64_t>(entry.sizeBytes) > fileSize_ - offset) {
            setError(errorOut, "ISO file extent exceeds image bounds.");
            return false;
        }
        outBytes.resize(entry.sizeBytes);
        if (entry.sizeBytes == 0) return true;
        if (!readExact(offset, outBytes.data(), outBytes.size())) {
            outBytes.clear();
            setError(errorOut, "Failed reading ISO file data.");
            return false;
        }
        return true;
    }

    bool extractFile(const IsoEntry& entry,
                     const std::filesystem::path& destFile,
                     std::string* errorOut = nullptr) const {
        if (!isOpen() || entry.isDirectory) {
            setError(errorOut, "ISO entry is not a readable file.");
            return false;
        }
        const std::uint64_t baseOffset =
            static_cast<std::uint64_t>(entry.extentLba) * blockSize_;
        if (baseOffset > fileSize_ ||
            static_cast<std::uint64_t>(entry.sizeBytes) > fileSize_ - baseOffset) {
            setError(errorOut, "ISO file extent exceeds image bounds.");
            return false;
        }
        std::error_code ec;
        if (destFile.has_parent_path()) {
            std::filesystem::create_directories(destFile.parent_path(), ec);
            if (ec) {
                setError(errorOut, "Failed to create output directory.");
                return false;
            }
        }
        detail::clearReadOnlyPermission(destFile);
        std::ofstream out(destFile, std::ios::binary | std::ios::trunc);
        if (!out.is_open()) {
            setError(errorOut, "Failed to open destination file for writing.");
            return false;
        }
        std::vector<std::uint8_t> buf(kCopyChunkBytes);
        std::uint64_t remaining = entry.sizeBytes;
        std::uint64_t cursor = baseOffset;
        while (remaining > 0) {
            const std::size_t toRead = static_cast<std::size_t>(
                std::min<std::uint64_t>(remaining, buf.size()));
            if (!readExact(cursor, buf.data(), toRead)) {
                out.close();
                std::filesystem::remove(destFile, ec);
                setError(errorOut, "Failed reading ISO file chunk.");
                return false;
            }
            out.write(reinterpret_cast<const char*>(buf.data()),
                      static_cast<std::streamsize>(toRead));
            if (!out.good()) {
                out.close();
                std::filesystem::remove(destFile, ec);
                setError(errorOut, "Failed writing extracted file chunk.");
                return false;
            }
            cursor += toRead;
            remaining -= toRead;
        }
        out.flush();
        if (!out.good()) {
            out.close();
            std::filesystem::remove(destFile, ec);
            setError(errorOut, "Failed flushing extracted file.");
            return false;
        }
        return true;
    }

private:
    static void setError(std::string* errorOut, std::string_view msg) {
        if (errorOut) {
            errorOut->assign(msg.data(), msg.size());
        }
    }

    bool readExact(std::uint64_t offset, std::uint8_t* dst, std::size_t len) const {
        if (offset > fileSize_ || static_cast<std::uint64_t>(len) > fileSize_ - offset) {
            return false;
        }
        if (len == 0) return true;
        stream_.clear();
        stream_.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
        if (!stream_.good()) return false;
        stream_.read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(len));
        return stream_.good() || static_cast<std::size_t>(stream_.gcount()) == len;
    }

    bool readDirectory(const std::string& prefixPath,
                       std::uint32_t dirLba,
                       std::uint32_t dirSize,
                       int depth,
                       std::unordered_set<std::uint32_t>& visitedDirs,
                       std::string* errorOut) {
        if (depth > kMaxIsoRecursionDepth) {
            setError(errorOut, "ISO directory nesting exceeds maximum depth.");
            return false;
        }
        if (dirSize > kMaxDirectoryBytes) {
            setError(errorOut, "ISO directory extent exceeds size limit.");
            return false;
        }
        if (!visitedDirs.insert(dirLba).second) {
            setError(errorOut, "ISO directory cycle detected.");
            return false;
        }
        struct VisitedGuard {
            std::unordered_set<std::uint32_t>& set;
            std::uint32_t key;
            ~VisitedGuard() { set.erase(key); }
        } visitedGuard{visitedDirs, dirLba};
        const std::uint64_t baseOffset = static_cast<std::uint64_t>(dirLba) * blockSize_;
        if (baseOffset > fileSize_ || static_cast<std::uint64_t>(dirSize) > fileSize_ - baseOffset) {
            setError(errorOut, "ISO directory extent exceeds image bounds.");
            return false;
        }
        std::vector<std::uint8_t> buf(dirSize);
        if (!readExact(baseOffset, buf.data(), buf.size())) {
            setError(errorOut, "Failed reading ISO directory extent.");
            return false;
        }

        std::size_t offset = 0;
        while (offset < buf.size()) {
            const std::uint8_t recLen = buf[offset];
            if (recLen == 0) {
                const std::size_t nextBlock = ((offset / blockSize_) + 1u) * blockSize_;
                if (nextBlock <= offset) break;
                offset = nextBlock;
                continue;
            }
            if (recLen < 34u || offset + recLen > buf.size()) {
                setError(errorOut, "Malformed ISO directory record.");
                return false;
            }
            const std::uint8_t* rec = &buf[offset];
            const std::uint32_t extentLba = detail::readLe32(&rec[2]);
            const std::uint32_t dataLen = detail::readLe32(&rec[10]);
            const std::uint8_t flags = rec[25];
            const std::uint8_t idLen = rec[32];
            if (static_cast<std::size_t>(33u) + idLen > recLen) {
                setError(errorOut, "Malformed ISO directory identifier length.");
                return false;
            }
            offset += recLen;

            if (idLen == 1u && (rec[33] == 0x00u || rec[33] == 0x01u)) {
                continue;  // '.' and '..'
            }
            const bool isDir = (flags & 0x02u) != 0;
            if (!isDir && (flags & 0x80u) != 0) {
                setError(errorOut, "Multi-extent ISO file is not supported.");
                return false;
            }

            if (usedJoliet_ && (idLen % 2u) != 0u) {
                setError(errorOut, "Malformed Joliet UTF-16BE directory identifier length.");
                return false;
            }
            std::string rawName = usedJoliet_
                                      ? detail::decodeUtf16Be(&rec[33], idLen)
                                      : detail::decodeLatin1(&rec[33], idLen);
            std::string name = detail::stripIsoVersionSuffix(std::move(rawName), isDir, usedJoliet_);
            if (!detail::isSafePathSegment(name)) {
                setError(errorOut, "Unsafe path segment detected in ISO directory.");
                return false;
            }

            std::string fullPath = prefixPath;
            fullPath.push_back('/');
            fullPath.append(name);

            IsoEntry entry{};
            entry.path = fullPath;
            entry.extentLba = extentLba;
            entry.sizeBytes = dataLen;
            entry.isDirectory = isDir;
            entries_.push_back(entry);

            if (isDir) {
                if (!readDirectory(fullPath, extentLba, dataLen, depth + 1, visitedDirs, errorOut)) {
                    return false;
                }
            }
        }
        return true;
    }

    std::filesystem::path isoPath_;
    mutable std::ifstream stream_;
    std::uint64_t fileSize_ = 0;
    std::uint32_t blockSize_ = kDefaultIsoBlockSize;
    bool usedJoliet_ = false;
    std::string volumeId_;
    std::vector<IsoEntry> entries_;
};

enum class SourceKind : std::uint8_t {
    Unknown = 0,
    IsoFile = 1,
    ExtractedIsoFolder = 2,
    InstalledFolder = 3,
};

inline const char* sourceKindName(SourceKind k) noexcept {
    switch (k) {
        case SourceKind::IsoFile: return "iso_file";
        case SourceKind::ExtractedIsoFolder: return "extracted_iso_folder";
        case SourceKind::InstalledFolder: return "installed_folder";
        default: return "unknown";
    }
}

struct GameSourceInfo {
    SourceKind kind = SourceKind::Unknown;
    std::filesystem::path sourcePath;
    std::filesystem::path gameSubdir;  // For ExtractedIsoFolder, points to Setup/
    bool valid = false;
    std::string error;
};

inline GameSourceInfo detectGameSource(const std::filesystem::path& sourcePath) {
    GameSourceInfo info{};
    info.sourcePath = sourcePath;
    std::error_code ec;
    if (sourcePath.empty() || !std::filesystem::exists(sourcePath, ec) || ec) {
        info.error = "Source path does not exist or is inaccessible.";
        return info;
    }
    if (std::filesystem::is_regular_file(sourcePath, ec) && !ec) {
        const std::string ext = detail::toLowerCopy(sourcePath.extension().u8string());
        const bool hasIsoMagic = detail::hasIsoMagicAtSector16(sourcePath);
        if (hasIsoMagic) {
            info.kind = SourceKind::IsoFile;
            info.valid = true;
            return info;
        }
        if (ext == ".iso") {
            info.error = "File has .iso extension but lacks a valid ISO9660 Primary/Joliet Volume Descriptor (CD001).";
            return info;
        }
        info.error = "Unsupported source file format (expected .iso or game folder).";
        return info;
    }
    if (std::filesystem::is_directory(sourcePath, ec) && !ec) {
        std::filesystem::path setupDir;
        if (detail::findChildCaseInsensitive(sourcePath, "Setup", setupDir, true)) {
            std::filesystem::path setupHome;
            std::filesystem::path setupExe;
            const bool hasHome = detail::findChildCaseInsensitive(setupDir, "Home", setupHome, true);
            const bool hasExe = detail::findChildCaseInsensitive(setupDir, "PrimalPrey.exe", setupExe, false);
            if (hasHome || hasExe) {
                info.kind = SourceKind::ExtractedIsoFolder;
                info.gameSubdir = setupDir;
                info.valid = true;
                return info;
            }
        }
        std::filesystem::path homeDir;
        std::filesystem::path exeFile;
        std::filesystem::path dinoCat;
        const bool hasHome = detail::findChildCaseInsensitive(sourcePath, "Home", homeDir, true);
        const bool hasExe = detail::findChildCaseInsensitive(sourcePath, "PrimalPrey.exe", exeFile, false);
        const bool hasCat = detail::findChildCaseInsensitive(sourcePath, "Dino.cat", dinoCat, false);
        if (hasHome && (hasExe || hasCat)) {
            info.kind = SourceKind::InstalledFolder;
            info.gameSubdir = sourcePath;
            info.valid = true;
            return info;
        }
        info.error = "Folder does not match an extracted Primal Prey ISO (/Setup/Home or /Setup/PrimalPrey.exe) or installed game folder (Home + PrimalPrey.exe/Dino.cat).";
        return info;
    }
    info.error = "Source path is neither a regular file nor a directory.";
    return info;
}

struct SetupPrepareOptions {
    std::filesystem::path sourcePath;
    std::filesystem::path destRoot;
    std::filesystem::path uprezOverlayDir;  // Optional: applied after base extraction
    bool preserveExisting = false;          // If true, do not overwrite existing files in destRoot
    bool dryRun = false;
    std::function<bool(std::string_view relativePath)> shouldSkip;
};

struct SetupPrepareResult {
    bool ok = false;
    SourceKind detectedKind = SourceKind::Unknown;
    std::string volumeId;
    bool usedJoliet = false;
    std::filesystem::path resolvedGameRoot;
    std::filesystem::path resolvedHomeDir;
    std::size_t filesExtracted = 0;
    std::size_t filesSkipped = 0;
    std::size_t uprezFilesApplied = 0;
    std::uint64_t bytesExtracted = 0;
    std::string error;
};

namespace detail {

inline bool copyFileChecked(const std::filesystem::path& src,
                            const std::filesystem::path& dst,
                            bool preserveExisting,
                            bool dryRun,
                            std::size_t& filesOut,
                            std::size_t& skippedOut,
                            std::uint64_t& bytesOut,
                            std::string& errorOut) {
    std::error_code ec;
    if (preserveExisting && std::filesystem::exists(dst, ec) && !ec) {
        ++skippedOut;
        return true;
    }
    const std::uintmax_t sz = std::filesystem::file_size(src, ec);
    if (ec) {
        errorOut = "Failed to query source file size.";
        return false;
    }
    if (!dryRun) {
        if (dst.has_parent_path()) {
            std::filesystem::create_directories(dst.parent_path(), ec);
            if (ec) {
                errorOut = "Failed to create destination directory.";
                return false;
            }
        }
        if (!preserveExisting) {
            clearReadOnlyPermission(dst);
        }
        std::filesystem::copy_file(src, dst,
                                   preserveExisting
                                       ? std::filesystem::copy_options::skip_existing
                                       : std::filesystem::copy_options::overwrite_existing,
                                   ec);
        if (ec) {
            errorOut = "Failed copying file into destination root.";
            return false;
        }
        clearReadOnlyPermission(dst);
    }
    ++filesOut;
    bytesOut += static_cast<std::uint64_t>(sz);
    return true;
}

struct FolderEntryToCopy {
    std::filesystem::path srcPath;
    std::filesystem::path relPath;
    bool isDir = false;
};

inline bool scanDirectoryTree(const std::filesystem::path& srcRoot,
                              const std::function<bool(std::string_view)>& shouldSkip,
                              std::vector<FolderEntryToCopy>& entriesOut,
                              std::size_t& skippedOut,
                              bool& foundNonCrackFileOut,
                              std::string& errorOut) {
    entriesOut.clear();
    foundNonCrackFileOut = false;
    std::error_code ec;
    if (!std::filesystem::is_directory(srcRoot, ec) || ec) {
        errorOut = "Source directory is missing or unreadable.";
        return false;
    }
    std::filesystem::recursive_directory_iterator it(
        srcRoot, std::filesystem::directory_options::skip_permission_denied, ec);
    if (ec) {
        errorOut = "Error iterating source directory.";
        return false;
    }
    const std::filesystem::recursive_directory_iterator end;
    for (; it != end; it.increment(ec)) {
        if (ec) {
            errorOut = "Error iterating source directory.";
            return false;
        }
        const auto& entry = *it;
        std::error_code relEc;
        const auto rel = std::filesystem::relative(entry.path(), srcRoot, relEc);
        if (relEc) {
            errorOut = "Failed computing relative path inside source directory.";
            return false;
        }
        const std::string relStr = rel.generic_u8string();
        if (!isSafeRelativePath(relStr)) {
            errorOut = "Unsafe relative path rejected during copy.";
            return false;
        }
        std::error_code typeEc;
        const bool isDir = entry.is_directory(typeEc);
        if (typeEc) {
            continue;
        }
        if (isCrackPath(relStr)) {
            if (isDir) {
                it.disable_recursion_pending();
            }
            ++skippedOut;
            continue;
        }
        if (shouldSkip && shouldSkip(relStr)) {
            if (isDir) {
                it.disable_recursion_pending();
            }
            ++skippedOut;
            continue;
        }
        if (!isDir) {
            if (!entry.is_regular_file(typeEc) || typeEc) continue;
            foundNonCrackFileOut = true;
        }
        entriesOut.push_back(FolderEntryToCopy{entry.path(), rel, isDir});
    }
    return true;
}

}  // namespace detail

inline SetupPrepareResult prepareGameData(const SetupPrepareOptions& opts) {
    SetupPrepareResult res{};
    if (opts.destRoot.empty()) {
        res.error = "Destination root path is empty.";
        return res;
    }
    {
        std::error_code destEc;
        if (std::filesystem::exists(opts.destRoot, destEc) && !destEc &&
            !std::filesystem::is_directory(opts.destRoot, destEc)) {
            res.error = "Destination root exists and is not a directory.";
            return res;
        }
    }

    const GameSourceInfo info = detectGameSource(opts.sourcePath);
    res.detectedKind = info.kind;
    if (!info.valid) {
        res.error = info.error;
        return res;
    }

    if (info.kind != SourceKind::IsoFile &&
        (detail::pathIsEqualOrInside(opts.destRoot, opts.sourcePath) ||
         detail::pathIsEqualOrInside(opts.sourcePath, opts.destRoot))) {
        res.error = "Destination root and source folder must not overlap.";
        return res;
    }
    if (!opts.uprezOverlayDir.empty()) {
        std::error_code overlayEc;
        if (!std::filesystem::is_directory(opts.uprezOverlayDir, overlayEc) || overlayEc) {
            res.error = "Uprez overlay path does not exist or is not a directory.";
            return res;
        }
        if (detail::pathIsEqualOrInside(opts.destRoot, opts.uprezOverlayDir) ||
            detail::pathIsEqualOrInside(opts.uprezOverlayDir, opts.destRoot)) {
            res.error = "Destination root and uprez overlay folder must not overlap.";
            return res;
        }
    }

    IsoImage iso;
    if (info.kind == SourceKind::IsoFile) {
        if (!iso.open(opts.sourcePath, &res.error)) {
            return res;
        }
        res.volumeId = iso.volumeId();
        res.usedJoliet = iso.usesJoliet();
    }

    std::vector<std::pair<const IsoEntry*, std::string>> isoEntriesToExtract;
    std::vector<detail::FolderEntryToCopy> folderEntriesToCopy;
    if (info.kind == SourceKind::IsoFile) {
        // Pre-scan /Setup/ before creating destRoot so invalid, missing-/Setup/,
        // or crack-only ISO images never leave behind an empty orphan directory.
        constexpr std::string_view kSetupPrefix = "/setup/";
        bool foundAnySetupEntry = false;
        bool foundNonCrackSetupEntry = false;
        std::vector<std::string> skippedDirPrefixes;
        for (const auto& e : iso.entries()) {
            if (e.path.size() < kSetupPrefix.size()) continue;
            if (!detail::iequalsAscii(std::string_view(e.path).substr(0, kSetupPrefix.size()),
                                      kSetupPrefix)) {
                continue;
            }
            foundAnySetupEntry = true;
            const std::string relStr = e.path.substr(kSetupPrefix.size());
            if (relStr.empty()) {
                continue;
            }
            if (!detail::isSafeRelativePath(relStr)) {
                res.error = "Unsafe relative path inside ISO /Setup/.";
                return res;
            }
            const std::string relLower = detail::toLowerCopy(relStr);
            bool insideSkippedDir = false;
            for (const auto& prefix : skippedDirPrefixes) {
                if (relLower.size() > prefix.size() &&
                    relLower.compare(0, prefix.size(), prefix) == 0) {
                    insideSkippedDir = true;
                    break;
                }
            }
            if (insideSkippedDir) {
                continue;
            }
            if (detail::isCrackPath(relStr)) {
                if (e.isDirectory) {
                    skippedDirPrefixes.push_back(relLower + "/");
                }
                ++res.filesSkipped;
                continue;
            }
            if (opts.shouldSkip && opts.shouldSkip(relStr)) {
                if (e.isDirectory) {
                    skippedDirPrefixes.push_back(relLower + "/");
                }
                ++res.filesSkipped;
                continue;
            }
            if (!e.isDirectory) {
                foundNonCrackSetupEntry = true;
            }
            isoEntriesToExtract.emplace_back(&e, relStr);
        }
        if (!foundAnySetupEntry) {
            res.error = "ISO image does not contain a /Setup/ game data directory.";
            return res;
        }
        if (!foundNonCrackSetupEntry) {
            res.error = "ISO /Setup/ directory contains no non-crack game data.";
            return res;
        }
    } else {
        // Pre-scan folder sources before creating destRoot so crack-only, empty,
        // or unsafe-path folder sources never leave behind an empty orphan directory.
        bool foundNonCrackFolderEntry = false;
        if (!detail::scanDirectoryTree(info.gameSubdir, opts.shouldSkip,
                                       folderEntriesToCopy, res.filesSkipped,
                                       foundNonCrackFolderEntry, res.error)) {
            return res;
        }
        if (!foundNonCrackFolderEntry) {
            res.error = "Source folder contains no non-crack game data.";
            return res;
        }
    }

    // Pre-scan optional uprez overlay before creating destRoot or extracting base
    // files so an unreadable/unsafe overlay never leaves partial state behind.
    std::vector<detail::FolderEntryToCopy> overlayEntriesToCopy;
    std::size_t overlaySkippedPreScan = 0;
    if (!opts.uprezOverlayDir.empty()) {
        bool overlayHasNonCrackFile = false;
        if (!detail::scanDirectoryTree(opts.uprezOverlayDir, {},
                                       overlayEntriesToCopy, overlaySkippedPreScan,
                                       overlayHasNonCrackFile, res.error)) {
            return res;
        }
        res.filesSkipped += overlaySkippedPreScan;
    }

    if (!opts.dryRun) {
        std::error_code ec;
        std::filesystem::create_directories(opts.destRoot, ec);
        if (ec) {
            res.error = "Failed to create destination root directory.";
            return res;
        }
    }

    if (info.kind == SourceKind::IsoFile) {
        for (const auto& [entryPtr, relStr] : isoEntriesToExtract) {
            const IsoEntry& e = *entryPtr;
            const std::filesystem::path dstPath = opts.destRoot / std::filesystem::u8path(relStr);
            if (e.isDirectory) {
                if (!opts.dryRun) {
                    std::error_code ec;
                    std::filesystem::create_directories(dstPath, ec);
                    if (ec) {
                        res.error = "Failed to create destination directory.";
                        return res;
                    }
                }
                continue;
            }
            std::error_code existsEc;
            if (opts.preserveExisting && std::filesystem::exists(dstPath, existsEc) && !existsEc) {
                ++res.filesSkipped;
                continue;
            }
            if (!opts.dryRun) {
                if (!iso.extractFile(e, dstPath, &res.error)) {
                    return res;
                }
            }
            ++res.filesExtracted;
            res.bytesExtracted += e.sizeBytes;
        }
    } else {
        for (const auto& fe : folderEntriesToCopy) {
            const std::filesystem::path dstPath = opts.destRoot / fe.relPath;
            if (fe.isDir) {
                if (!opts.dryRun) {
                    std::error_code typeEc;
                    std::filesystem::create_directories(dstPath, typeEc);
                    if (typeEc) {
                        res.error = "Failed to create destination directory.";
                        return res;
                    }
                }
                continue;
            }
            if (!detail::copyFileChecked(fe.srcPath, dstPath,
                                         opts.preserveExisting, opts.dryRun,
                                         res.filesExtracted, res.filesSkipped,
                                         res.bytesExtracted, res.error)) {
                return res;
            }
        }
    }

    res.resolvedGameRoot = opts.destRoot;
    std::filesystem::path resolvedHome;
    if (!opts.dryRun &&
        detail::findChildCaseInsensitive(opts.destRoot, "Home", resolvedHome, true)) {
        res.resolvedHomeDir = resolvedHome;
    } else {
        res.resolvedHomeDir = opts.destRoot / "Home";
    }

    // Apply optional uprez asset overlay AFTER base extraction so Clint's
    // full-resolution uprez assets override stock textures/art cleanly.
    // Supported layouts for uprezOverlayDir:
    //   1. Wrapped in Home/ (copied into destRoot).
    //   2. Direct Home contents containing 2d art/ or models/ (copied into resolvedHomeDir).
    //   3. Topaz pack root containing jpeg/ and/or embedded/ (copied into resolvedHomeDir,
    //      jpeg first then embedded so embedded PNGs take precedence).
    //   4. Otherwise copied directly into destRoot.
    if (!opts.uprezOverlayDir.empty()) {
        std::error_code ec;
        if (std::filesystem::is_directory(opts.uprezOverlayDir, ec) && !ec) {
            // Apply the pre-scanned overlay entries (validated before destRoot
            // was created) so the overlay is never re-walked after extraction.
            auto applyOverlay = [&](const std::filesystem::path& dstDir,
                                    std::string_view stripPrefix) -> bool {
                std::size_t overlayApplied = 0;
                std::size_t overlaySkipped = 0;
                std::uint64_t overlayBytes = 0;
                for (const auto& fe : overlayEntriesToCopy) {
                    std::filesystem::path rel = fe.relPath;
                    if (!stripPrefix.empty()) {
                        const std::string relStr = fe.relPath.generic_u8string();
                        const std::size_t slash = relStr.find('/');
                        const std::string first =
                            slash == std::string::npos ? relStr : relStr.substr(0, slash);
                        if (!detail::iequalsAscii(first, stripPrefix)) {
                            continue;
                        }
                        if (slash == std::string::npos) {
                            continue;  // the jpeg/ or embedded/ container itself
                        }
                        rel = std::filesystem::path(relStr.substr(slash + 1));
                    }
                    const std::filesystem::path dstPath = dstDir / rel;
                    if (fe.isDir) {
                        if (!opts.dryRun) {
                            std::error_code typeEc;
                            std::filesystem::create_directories(dstPath, typeEc);
                            if (typeEc) {
                                res.error = "Failed to create destination directory.";
                                return false;
                            }
                        }
                        continue;
                    }
                    if (!detail::copyFileChecked(fe.srcPath, dstPath,
                                                 false, opts.dryRun,
                                                 overlayApplied, overlaySkipped,
                                                 overlayBytes, res.error)) {
                        return false;
                    }
                }
                res.uprezFilesApplied += overlayApplied;
                res.filesSkipped += overlaySkipped;
                res.bytesExtracted += overlayBytes;
                return true;
            };

            std::filesystem::path childPath;
            std::filesystem::path jpegDir;
            std::filesystem::path embeddedDir;
            const bool hasHome =
                detail::findChildCaseInsensitive(opts.uprezOverlayDir, "Home", childPath, true);
            const bool has2dArt =
                detail::findChildCaseInsensitive(opts.uprezOverlayDir, "2d art", childPath, true);
            const bool hasModels =
                detail::findChildCaseInsensitive(opts.uprezOverlayDir, "models", childPath, true);
            const bool hasJpeg =
                detail::findChildCaseInsensitive(opts.uprezOverlayDir, "jpeg", jpegDir, true);
            const bool hasEmbedded =
                detail::findChildCaseInsensitive(opts.uprezOverlayDir, "embedded", embeddedDir, true);

            if (hasHome) {
                if (!applyOverlay(opts.destRoot, {})) {
                    return res;
                }
            } else if (has2dArt || hasModels) {
                if (!applyOverlay(res.resolvedHomeDir, {})) {
                    return res;
                }
            } else if (hasJpeg || hasEmbedded) {
                if (hasJpeg && !applyOverlay(res.resolvedHomeDir, jpegDir.filename().u8string())) {
                    return res;
                }
                if (hasEmbedded && !applyOverlay(res.resolvedHomeDir, embeddedDir.filename().u8string())) {
                    return res;
                }
            } else {
                if (!applyOverlay(opts.destRoot, {})) {
                    return res;
                }
            }
        }
    }

    res.ok = true;
    return res;
}


// Scans a single directory (non-recursive) for a dropped Primal Prey .iso image.
// Prefers filenames containing "primal" or "prey" if multiple .iso files exist.
inline std::filesystem::path findDroppedIso(const std::filesystem::path& dir) {
    std::error_code ec;
    if (dir.empty() || !std::filesystem::is_directory(dir, ec) || ec) {
        return {};
    }
    std::vector<std::filesystem::path> preferred;
    std::vector<std::filesystem::path> others;
    for (const auto& ent : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) break;
        std::error_code fEc;
        if (!ent.is_regular_file(fEc) || fEc) continue;
        const std::string ext = ent.path().extension().u8string();
        if (!detail::iequalsAscii(ext, ".iso")) continue;
        std::string lowerName = ent.path().filename().u8string();
        for (char& ch : lowerName) {
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        }
        if (lowerName.find("primal") != std::string::npos ||
            lowerName.find("prey") != std::string::npos) {
            preferred.push_back(ent.path());
        } else {
            others.push_back(ent.path());
        }
    }
    auto pick = [](std::vector<std::filesystem::path>& v) -> std::filesystem::path {
        std::sort(v.begin(), v.end());
        return v.front();
    };
    if (!preferred.empty()) return pick(preferred);
    if (!others.empty()) return pick(others);
    return {};
}

// Easy-install first-run helper: if a player drops Primal-Prey-V100.iso next to
// the executable (or in the current working directory), extract /Setup/* (never
// /Crack/, source strictly read-only) into <exeDir>/game-data and return its Home dir.
// If no .iso is found, returns empty path and leaves errorOut empty.
// If an .iso is found but extraction fails, returns empty path and sets errorOut.
inline std::filesystem::path autoPrepareDroppedIso(
    const std::filesystem::path& exeDir,
    const std::filesystem::path& cwd,
    std::string& errorOut) {
    errorOut.clear();
    std::filesystem::path isoPath = findDroppedIso(exeDir);
    if (isoPath.empty() && !cwd.empty() && cwd != exeDir) {
        isoPath = findDroppedIso(cwd);
    }
    if (isoPath.empty()) {
        return {};
    }
    SetupPrepareOptions opts{};
    opts.sourcePath = isoPath;
    opts.destRoot = exeDir / "game-data";
    const SetupPrepareResult res = prepareGameData(opts);
    if (!res.ok) {
        errorOut = "Found ISO '" + isoPath.filename().u8string() +
                   "' but could not extract Primal Prey game data: " + res.error +
                   " Place a valid Primal Prey PC ISO (Primal-Prey-V100.iso) in '" +
                   exeDir.u8string() + "' or pass --home <path-to-Home>.";
        return {};
    }
    return res.resolvedHomeDir;
}

}  // namespace pp::app::iso_setup
