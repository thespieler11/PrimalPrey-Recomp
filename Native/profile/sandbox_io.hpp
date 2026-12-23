#pragma once

#include "assets.hpp"
#include "core/saves.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace pp::profile {

namespace detail {

inline char toLowerAsciiChar(char c) noexcept {
    const auto u = static_cast<unsigned char>(c);
    if (u >= 'A' && u <= 'Z') {
        return static_cast<char>(u - 'A' + 'a');
    }
    return c;
}

inline std::string toLowerAscii(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        out.push_back(toLowerAsciiChar(c));
    }
    return out;
}

inline std::string normalizeSlashesLower(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '\\') {
            out.push_back('/');
        } else {
            out.push_back(toLowerAsciiChar(c));
        }
    }
    return out;
}

inline bool isEnvVarReferencedOrMatched(const std::string& normLower, const char* envName) {
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    const char* raw = std::getenv(envName);
#if defined(_MSC_VER)
#pragma warning(pop)
#endif
    if (raw == nullptr || raw[0] == '\0') {
        return false;
    }
    std::string envNorm = normalizeSlashesLower(raw);
    while (envNorm.size() > 1 && envNorm.back() == '/') {
        envNorm.pop_back();
    }
    if (envNorm.empty()) {
        return false;
    }
    return normLower == envNorm || normLower.rfind(envNorm + "/", 0) == 0;
}

inline bool hasParentTraversalSegment(const std::filesystem::path& p) {
    for (const auto& part : p) {
        if (part == "..") {
            return true;
        }
    }
    return false;
}

inline bool isDriveOrFilesystemRoot(const std::filesystem::path& p) {
    const auto norm = p.lexically_normal();
    return norm == norm.root_path();
}

inline std::string stripTrailingSlashes(std::string s) {
    while (s.size() > 1 && s.back() == '/') {
        s.pop_back();
    }
    return s;
}

inline bool isWindowsReservedName(std::string_view name) {
    const std::size_t dotPos = name.find('.');
    std::string stem = toLowerAscii(dotPos == std::string_view::npos ? name : name.substr(0, dotPos));
    while (!stem.empty() && stem.back() == ' ') {
        stem.pop_back();
    }
    if (stem == "con" || stem == "prn" || stem == "aux" || stem == "nul") {
        return true;
    }
    if (stem.size() == 4u && stem[3] >= '1' && stem[3] <= '9') {
        const std::string_view prefix(stem.data(), 3u);
        if (prefix == "com" || prefix == "lpt") {
            return true;
        }
    }
    return false;
}

inline bool isSpaceAscii(unsigned char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

inline bool sameExistingPath(const std::filesystem::path& a,
                             const std::filesystem::path& b) noexcept {
    std::error_code ec;
    return std::filesystem::equivalent(a, b, ec) && !ec;
}

inline std::string_view trimAscii(std::string_view s) noexcept {
    while (!s.empty() && isSpaceAscii(static_cast<unsigned char>(s.front()))) {
        s.remove_prefix(1);
    }
    while (!s.empty() && isSpaceAscii(static_cast<unsigned char>(s.back()))) {
        s.remove_suffix(1);
    }
    return s;
}

inline bool hasNonWhitespace(std::string_view s) noexcept {
    return !trimAscii(s).empty();
}

inline void validateNoLineBreakOrNull(std::string_view text, const char* context) {
    for (char c : text) {
        require(c != '\0' && c != '\r' && c != '\n', context);
    }
}

inline void validateTrophyWord(std::string_view word, const char* context) {
    require(!word.empty(), context);
    for (unsigned char c : word) {
        require(c > 0x20u && c != 0x7Fu, context);
    }
}

} // namespace detail

// Exact filenames observed in Primal Prey 1.0.0.1 and core/saves.hpp.
inline constexpr std::string_view kConfigFileName = "config.cfg";
inline constexpr std::string_view kConfigBackupsDirName = "config_backups";
inline constexpr std::string_view kProfileBackupsDirName = "profile_backups";
inline constexpr std::string_view kDinoPrefsFileName = "DinoPrefs.txt";
inline constexpr std::string_view kTrophiesFileName = "trophies.txt";

// Strictly validated caller-supplied sandbox directory.
// SAFETY RULE: rejects empty paths, filesystem roots, %APPDATA%, %LOCALAPPDATA%,
// %USERPROFILE% top-level, any path containing "gamevault" or "/appdata/", and
// literal unexpanded "%appdata%" references.
class SandboxRoot {
public:
    SandboxRoot() = default;

    static SandboxRoot fromPath(const std::filesystem::path& candidate) {
        const std::string raw = candidate.string();
        require(!raw.empty() && detail::hasNonWhitespace(raw), "sandbox path must not be empty");
        require(!detail::hasParentTraversalSegment(candidate),
                "sandbox path must not contain '..' traversal");

        const std::string rawNorm = detail::normalizeSlashesLower(raw);
        require(rawNorm != "//." && rawNorm.rfind("//./", 0) != 0,
                "sandbox path must not use Win32 device namespace");
        require(rawNorm != "//?/" && rawNorm != "//?" &&
                    rawNorm.rfind("//?/globalroot", 0) != 0 &&
                    rawNorm.rfind("//?/volume{", 0) != 0,
                "sandbox path must not use reserved extended-length device path");
        require(rawNorm.find("%appdata%") == std::string::npos,
                "sandbox path must not reference %APPDATA%");
        require(rawNorm.find("%localappdata%") == std::string::npos,
                "sandbox path must not reference %LOCALAPPDATA%");
        require(rawNorm.find("gamevault") == std::string::npos,
                "sandbox path must not point inside GameVault");

        require(candidate.is_absolute(), "sandbox path must be absolute");

        std::error_code ec;
        std::filesystem::path canonical = std::filesystem::weakly_canonical(candidate, ec);
        require(!ec, "sandbox path could not be normalized");
        require(!detail::isDriveOrFilesystemRoot(canonical),
                "sandbox path must not be a filesystem root");

        const std::string norm =
            detail::stripTrailingSlashes(detail::normalizeSlashesLower(canonical.string()));
        require(norm.find("gamevault") == std::string::npos,
                "sandbox path must not resolve inside GameVault");

        // On Windows, std::filesystem::temp_directory_path() typically lives under
        // AppData/Local/Temp. Permit strict subdirectories of the OS temp directory
        // while still rejecting %APPDATA%, non-Temp %LOCALAPPDATA%, and /AppData/.
        std::error_code tempEc;
        const std::filesystem::path tempCanonical =
            std::filesystem::weakly_canonical(std::filesystem::temp_directory_path(tempEc), tempEc);
        bool inOsTempSubdir = false;
        if (!tempEc && !tempCanonical.empty()) {
            std::string tempNorm = detail::normalizeSlashesLower(tempCanonical.string());
            while (tempNorm.size() > 1 && tempNorm.back() == '/') {
                tempNorm.pop_back();
            }
            if (!tempNorm.empty() && norm.rfind(tempNorm + "/", 0) == 0) {
                inOsTempSubdir = true;
            }
        }

        if (!inOsTempSubdir) {
            require(norm.find("/appdata/") == std::string::npos &&
                        norm.rfind("/appdata") != (norm.size() >= 8 ? norm.size() - 8 : std::string::npos),
                    "sandbox path must not resolve inside AppData");
            require(!detail::isEnvVarReferencedOrMatched(norm, "APPDATA"),
                    "sandbox path must not resolve inside %APPDATA%");
            require(!detail::isEnvVarReferencedOrMatched(norm, "LOCALAPPDATA"),
                    "sandbox path must not resolve inside %LOCALAPPDATA%");
        } else {
            require(norm.find("/appdata/roaming") == std::string::npos,
                    "sandbox path must not resolve inside AppData/Roaming");
        }

        SandboxRoot root;
        root.path_ = std::move(canonical);
        return root;
    }

    bool valid() const noexcept { return !path_.empty(); }
    const std::filesystem::path& path() const noexcept { return path_; }

    // Validate a single path component (file or profile folder name).
    static void validateComponent(std::string_view name) {
        require(!name.empty(), "sandbox component name must not be empty");
        require(name != "." && name != "..", "sandbox component name must not be '.' or '..'");
        require(name.size() <= 64u, "sandbox component name exceeds 64 bytes");
        for (unsigned char c : name) {
            require(c >= 0x20u && c != 0x7Fu, "sandbox component contains control byte");
            require(c != '/' && c != '\\' && c != ':', "sandbox component contains path separator");
            require(c != '<' && c != '>' && c != '"' && c != '|' && c != '?' && c != '*',
                    "sandbox component contains forbidden filename character");
        }
        require(name.back() != ' ' && name.back() != '.',
                "sandbox component must not end with space or dot");
        require(!detail::isWindowsReservedName(name),
                "sandbox component must not be a Windows reserved device name");
    }

    // Validate an episode marker basename: ep11.dat..ep43.dat.
    static void validateEpisodeBasename(std::string_view basename) {
        require(basename.size() == 8u &&
                    basename[0] == 'e' && basename[1] == 'p' &&
                    basename[2] >= '1' && basename[2] <= '4' &&
                    basename[3] >= '1' && basename[3] <= '3' &&
                    basename.substr(4) == ".dat",
                "invalid episode marker basename");
    }

    std::filesystem::path resolveChild(std::string_view component) const {
        require(valid(), "sandbox root is not initialized");
        validateComponent(component);
        const std::filesystem::path target = (path_ / std::filesystem::path(component)).lexically_normal();
        ensureContained(target);
        return target;
    }

    std::filesystem::path resolveNested(std::initializer_list<std::string_view> components) const {
        require(valid(), "sandbox root is not initialized");
        require(components.size() > 0, "sandbox nested path requires at least one component");
        std::filesystem::path target = path_;
        for (std::string_view comp : components) {
            validateComponent(comp);
            target /= std::filesystem::path(comp);
        }
        target = target.lexically_normal();
        ensureContained(target);
        return target;
    }

    void ensureDirectoryExists(const std::filesystem::path& dir) const {
        ensureContained(dir);
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        require(!ec, "failed to create directory inside sandbox");
    }

    std::string readTextFile(const std::filesystem::path& target) const {
        ensureContained(target);
        {
            std::error_code dirEc;
            const bool isDir = std::filesystem::is_directory(target, dirEc);
            require(dirEc || !isDir, "sandbox read target must not be a directory");
        }
        std::ifstream in(target, std::ios::binary);
        require(static_cast<bool>(in), "failed to open sandbox file for reading");
        in.seekg(0, std::ios::end);
        const auto size = in.tellg();
        require(size >= 0 && static_cast<std::uint64_t>(size) <= kMaxSaveInputBytes,
                "sandbox file exceeds 1 MiB limit");
        in.seekg(0, std::ios::beg);
        std::string content;
        content.resize(static_cast<std::size_t>(size));
        if (size > 0) {
            in.read(content.data(), size);
            require(static_cast<bool>(in), "failed to read sandbox file");
        }
        return content;
    }

    std::optional<std::string> readTextFileIfExists(const std::filesystem::path& target) const {
        ensureContained(target);
        std::error_code ec;
        if (!std::filesystem::exists(target, ec) || ec) {
            return std::nullopt;
        }
        return readTextFile(target);
    }

    void writeTextFileAtomic(const std::filesystem::path& target, std::string_view content) const {
        require(content.size() <= kMaxSaveInputBytes, "save output exceeds 1 MiB limit");
        ensureContained(target);
        {
            std::error_code dirEc;
            const bool isDir = std::filesystem::is_directory(target, dirEc);
            require(dirEc || !isDir, "sandbox write target must not be a directory");
        }
        const std::filesystem::path parent = target.parent_path();
        ensureDirectoryExists(parent);

        const std::filesystem::path tmp =
            parent / (target.filename().string() + ".tmp");
        ensureContained(tmp);

        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            require(static_cast<bool>(out), "failed to open sandbox temp file for writing");
            out.write(content.data(), static_cast<std::streamsize>(content.size()));
            out.flush();
            if (!out) {
                out.close();
                std::error_code rmEc;
                std::filesystem::remove(tmp, rmEc);
                require(false, "failed to write sandbox temp file");
            }
        }

        std::error_code ec;
        std::filesystem::rename(tmp, target, ec);
        if (ec) {
            // Windows rename may fail if destination exists; remove destination and retry inside sandbox.
            ec.clear();
            std::filesystem::remove(target, ec);
            ec.clear();
            std::filesystem::rename(tmp, target, ec);
            if (ec) {
                std::error_code rmEc;
                std::filesystem::remove(tmp, rmEc);
                require(false, "failed to atomically replace sandbox file");
            }
        }
    }

    bool removeFileIfExists(const std::filesystem::path& target) const {
        ensureContained(target);
        std::error_code ec;
        if (std::filesystem::is_directory(target, ec) && !ec) {
            return false;
        }
        ec.clear();
        return std::filesystem::remove(target, ec) && !ec;
    }

private:
    void ensureContained(const std::filesystem::path& target) const {
        require(valid(), "sandbox root is not initialized");
        std::error_code ec;
        const std::filesystem::path resolved = std::filesystem::weakly_canonical(target, ec);
        require(!ec, "failed to resolve sandbox target path");
        const std::string rootNorm = detail::normalizeSlashesLower(path_.string());
        const std::string targetNorm = detail::normalizeSlashesLower(resolved.string());
        std::string prefix = rootNorm;
        if (prefix.empty() || prefix.back() != '/') {
            prefix.push_back('/');
        }
        require(targetNorm == rootNorm || targetNorm.rfind(prefix, 0) == 0,
                "path escapes sandbox directory");
    }

    std::filesystem::path path_;
};

// ---------------------------------------------------------------------------
// Save Script Writers (config.cfg / DinoPrefs.txt)
// Verified syntax from core/saves.hpp and _local_disasm/strings_gameplay.txt:
//   set <key> "<value>"   (or unquoted integer)
//   bind <key> "<cmd1>" "<cmd2>"
//   layout <key> <arg1> <arg2>
//   -- comment
// ---------------------------------------------------------------------------

inline std::string quoteScriptValue(std::string_view value) {
    for (unsigned char c : value) {
        require(c != '"' && c != '\0' && c != '\r' && c != '\n',
                "save script value contains illegal character");
    }
    std::string out;
    out.reserve(value.size() + 2);
    out.push_back('"');
    out.append(value);
    out.push_back('"');
    return out;
}

inline std::string serializeSaveScript(const SaveScript& script) {
    std::string out;
    for (const auto& entry : script.entries) {
        switch (entry.kind) {
            case ScriptKind::blank:
                out.append("\r\n");
                break;
            case ScriptKind::comment:
                detail::validateNoLineBreakOrNull(entry.comment,
                                                  "save script comment contains illegal character");
                out.append(entry.comment);
                out.append("\r\n");
                break;
            case ScriptKind::set:
                require(entry.args.size() == 2u, "set entry requires 2 args");
                require(!entry.args[0].text.empty(), "save script set key must not be empty");
                detail::validateNoLineBreakOrNull(entry.args[0].text,
                                                  "save script set key contains illegal character");
                out.append("set ");
                out.append(entry.args[0].text);
                out.push_back(' ');
                if (entry.args[1].quoted) {
                    out.append(quoteScriptValue(entry.args[1].text));
                } else {
                    detail::validateNoLineBreakOrNull(entry.args[1].text,
                                                      "save script value contains illegal character");
                    out.append(entry.args[1].text);
                }
                out.append("\r\n");
                break;
            case ScriptKind::bind:
                require(entry.args.size() == 3u, "bind entry requires 3 args");
                require(!entry.args[0].text.empty(), "save script bind key must not be empty");
                detail::validateNoLineBreakOrNull(entry.args[0].text,
                                                  "save script bind key contains illegal character");
                out.append("bind ");
                out.append(entry.args[0].text);
                out.push_back(' ');
                if (entry.args[1].quoted) {
                    out.append(quoteScriptValue(entry.args[1].text));
                } else {
                    detail::validateNoLineBreakOrNull(entry.args[1].text,
                                                      "save script bind arg contains illegal character");
                    out.append(entry.args[1].text);
                }
                out.push_back(' ');
                if (entry.args[2].quoted) {
                    out.append(quoteScriptValue(entry.args[2].text));
                } else {
                    detail::validateNoLineBreakOrNull(entry.args[2].text,
                                                      "save script bind arg contains illegal character");
                    out.append(entry.args[2].text);
                }
                out.append("\r\n");
                break;
            case ScriptKind::layout:
                require(entry.args.size() == 3u, "layout entry requires 3 args");
                require(!entry.args[0].text.empty(), "save script layout key must not be empty");
                detail::validateNoLineBreakOrNull(entry.args[0].text,
                                                  "save script layout key contains illegal character");
                out.append("layout ");
                out.append(entry.args[0].text);
                out.push_back(' ');
                if (entry.args[1].quoted) {
                    out.append(quoteScriptValue(entry.args[1].text));
                } else {
                    detail::validateNoLineBreakOrNull(entry.args[1].text,
                                                      "save script layout arg contains illegal character");
                    out.append(entry.args[1].text);
                }
                out.push_back(' ');
                if (entry.args[2].quoted) {
                    out.append(quoteScriptValue(entry.args[2].text));
                } else {
                    detail::validateNoLineBreakOrNull(entry.args[2].text,
                                                      "save script layout arg contains illegal character");
                    out.append(entry.args[2].text);
                }
                out.append("\r\n");
                break;
            case ScriptKind::unknown:
                if (entry.commandQuoted) {
                    out.append(quoteScriptValue(entry.command));
                } else {
                    detail::validateNoLineBreakOrNull(entry.command,
                                                      "save script command contains illegal character");
                    out.append(entry.command);
                }
                for (const auto& arg : entry.args) {
                    out.push_back(' ');
                    if (arg.quoted) {
                        out.append(quoteScriptValue(arg.text));
                    } else {
                        detail::validateNoLineBreakOrNull(arg.text,
                                                          "save script arg contains illegal character");
                        out.append(arg.text);
                    }
                }
                out.append("\r\n");
                break;
        }
        require(out.size() <= kMaxSaveInputBytes, "serialized save script exceeds 1 MiB limit");
    }
    return out;
}

inline void upsertSetRecord(SaveScript& script, std::string_view key, std::string_view value, bool quoted = true) {
    const std::string_view trimmedKey = detail::trimAscii(key);
    require(!trimmedKey.empty(), "set key must not be empty");
    for (unsigned char c : trimmedKey) {
        require(c > 0x20u && c != 0x7Fu, "set key must not contain whitespace or control characters");
    }
    // Update the last matching `set` entry to match last-wins semantics in getLastSetValue/getLastSetInt.
    for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
        if (it->kind == ScriptKind::set && it->args.size() == 2u && it->args[0].text == trimmedKey) {
            it->args[1].text = std::string(value);
            it->args[1].quoted = quoted;
            it->setInt.reset();
            return;
        }
    }
    ScriptEntry e;
    e.kind = ScriptKind::set;
    e.line = script.entries.size() + 1u;
    e.command = "set";
    e.args.push_back({std::string(trimmedKey), false});
    e.args.push_back({std::string(value), quoted});
    script.entries.push_back(std::move(e));
}

inline void upsertSetInt(SaveScript& script, std::string_view key, std::int32_t value, bool quoted = false) {
    const std::string_view trimmedKey = detail::trimAscii(key);
    upsertSetRecord(script, trimmedKey, std::to_string(value), quoted);
    for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
        if (it->kind == ScriptKind::set && it->args.size() == 2u && it->args[0].text == trimmedKey) {
            it->setInt = value;
            break;
        }
    }
}

inline std::optional<std::string> getLastSetValue(const SaveScript& script, std::string_view key) {
    const std::string_view trimmed = detail::trimAscii(key);
    if (trimmed.empty()) {
        return std::nullopt;
    }
    const auto matches = findSetRecords(script, trimmed);
    if (matches.empty()) {
        return std::nullopt;
    }
    return matches.back().value.text;
}

inline std::optional<std::int32_t> getLastSetInt(const SaveScript& script, std::string_view key) {
    const std::string_view trimmed = detail::trimAscii(key);
    if (trimmed.empty()) {
        return std::nullopt;
    }
    const auto matches = findSetRecords(script, trimmed);
    if (matches.empty()) {
        return std::nullopt;
    }
    return matches.back().setInt;
}

// Returns unique active `set <key> <value>` records in last-seen order using
// last-wins semantics (matching getLastSetValue/getLastSetInt and listBindRecords).
inline std::vector<SetRecord> listSetRecords(const SaveScript& script) {
    std::vector<SetRecord> out;
    for (const auto& entry : script.entries) {
        if (entry.kind != ScriptKind::set || entry.args.size() != 2u) {
            continue;
        }
        const std::string& key = entry.args[0].text;
        SetRecord rec;
        rec.line = entry.line;
        rec.key = key;
        rec.value = entry.args[1];
        rec.setInt = entry.setInt;
        auto it = std::find_if(out.begin(), out.end(),
                               [&](const SetRecord& r) { return r.key == key; });
        if (it != out.end()) {
            *it = std::move(rec);
        } else {
            out.push_back(std::move(rec));
        }
    }
    return out;
}

inline std::size_t countSetRecords(const SaveScript& script) {
    return listSetRecords(script).size();
}

inline bool hasSetKey(const SaveScript& script, std::string_view key) {
    return getLastSetValue(script, key).has_value();
}

// Removes all `set <key> <value>` entries matching <key> while preserving
// `bind`, `layout`, and other `set` records. Returns true if any entry was removed.
inline bool removeSetRecord(SaveScript& script, std::string_view key) {
    const std::string_view trimmed = detail::trimAscii(key);
    if (trimmed.empty()) {
        return false;
    }
    const std::size_t before = script.entries.size();
    script.entries.erase(
        std::remove_if(script.entries.begin(), script.entries.end(),
                       [&](const ScriptEntry& e) {
                           return e.kind == ScriptKind::set && e.args.size() == 2u &&
                                  e.args[0].text == trimmed;
                       }),
        script.entries.end());
    return script.entries.size() != before;
}

// Removes all `set` records while preserving `bind`, `layout`, and comments.
// Returns the number of entries removed.
inline std::size_t removeAllSetRecords(SaveScript& script) {
    const std::size_t before = script.entries.size();
    script.entries.erase(
        std::remove_if(script.entries.begin(), script.entries.end(),
                       [](const ScriptEntry& e) {
                           return e.kind == ScriptKind::set;
                       }),
        script.entries.end());
    return before - script.entries.size();
}

// Copies the last-wins `set` record from <srcKey> to <dstKey> (preserving
// value, quoted flag, and optional parsed integer). Returns false if <srcKey>
// has no active `set` record. Validates both keys against whitespace/control chars.
inline bool copySetRecord(SaveScript& script,
                          std::string_view srcKey,
                          std::string_view dstKey) {
    const std::string_view trimmedSrc = detail::trimAscii(srcKey);
    const std::string_view trimmedDst = detail::trimAscii(dstKey);
    require(!trimmedSrc.empty() && !trimmedDst.empty(), "set key must not be empty");
    for (unsigned char c : trimmedSrc) {
        require(c > 0x20u && c != 0x7Fu,
                "set key must not contain whitespace or control characters");
    }
    for (unsigned char c : trimmedDst) {
        require(c > 0x20u && c != 0x7Fu,
                "set key must not contain whitespace or control characters");
    }
    const auto matches = findSetRecords(script, trimmedSrc);
    if (matches.empty()) {
        return false;
    }
    if (trimmedSrc == trimmedDst) {
        return true;
    }
    const SetRecord& src = matches.back();
    upsertSetRecord(script, trimmedDst, src.value.text, src.value.quoted);
    if (src.setInt.has_value()) {
        for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
            if (it->kind == ScriptKind::set && it->args.size() == 2u &&
                it->args[0].text == trimmedDst) {
                it->setInt = src.setInt;
                break;
            }
        }
    }
    return true;
}

// Returns unique active `set` keys whose names begin with <prefix> using
// last-wins semantics. Empty prefix returns all unique active `set` keys.
inline std::vector<std::string> findSetKeysWithPrefix(const SaveScript& script,
                                                      std::string_view prefix) {
    const std::string_view trimmed = detail::trimAscii(prefix);
    std::vector<std::string> keys;
    for (const auto& rec : listSetRecords(script)) {
        if (trimmed.empty() || rec.key.rfind(trimmed, 0) == 0) {
            keys.push_back(rec.key);
        }
    }
    return keys;
}

// Returns the count of unique active `set` keys whose names begin with <prefix>.
inline std::size_t countSetKeysWithPrefix(const SaveScript& script,
                                          std::string_view prefix) {
    return findSetKeysWithPrefix(script, prefix).size();
}

// Removes all `set` records whose key begins with <prefix> while preserving
// `bind`, `layout`, and non-matching `set` records. Empty prefix is a no-op
// (use removeAllSetRecords to clear all). Returns the number of entries removed.
inline std::size_t removeSetKeysWithPrefix(SaveScript& script,
                                           std::string_view prefix) {
    const std::string_view trimmed = detail::trimAscii(prefix);
    if (trimmed.empty()) {
        return 0;
    }
    const std::size_t before = script.entries.size();
    script.entries.erase(
        std::remove_if(script.entries.begin(), script.entries.end(),
                       [trimmed](const ScriptEntry& e) {
                           return e.kind == ScriptKind::set && e.args.size() == 2u &&
                                  e.args[0].text.rfind(trimmed, 0) == 0;
                       }),
        script.entries.end());
    return before - script.entries.size();
}

// Moves the last-wins `set` record from <oldKey> to <newKey> (preserving value,
// quoted flag, and optional parsed integer). Returns false if <oldKey> has no
// active `set` record. If <oldKey> == <newKey> and present, returns true without
// modifying entries. Validates both keys against whitespace/control chars.
inline bool renameSetRecord(SaveScript& script,
                            std::string_view oldKey,
                            std::string_view newKey) {
    const std::string_view trimmedOld = detail::trimAscii(oldKey);
    const std::string_view trimmedNew = detail::trimAscii(newKey);
    require(!trimmedOld.empty() && !trimmedNew.empty(), "set key must not be empty");
    for (unsigned char c : trimmedOld) {
        require(c > 0x20u && c != 0x7Fu,
                "set key must not contain whitespace or control characters");
    }
    for (unsigned char c : trimmedNew) {
        require(c > 0x20u && c != 0x7Fu,
                "set key must not contain whitespace or control characters");
    }
    const auto matches = findSetRecords(script, trimmedOld);
    if (matches.empty()) {
        return false;
    }
    if (trimmedOld == trimmedNew) {
        return true;
    }
    const SetRecord src = matches.back();
    removeSetRecord(script, trimmedOld);
    upsertSetRecord(script, trimmedNew, src.value.text, src.value.quoted);
    if (src.setInt.has_value()) {
        for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
            if (it->kind == ScriptKind::set && it->args.size() == 2u &&
                it->args[0].text == trimmedNew) {
                it->setInt = src.setInt;
                break;
            }
        }
    }
    return true;
}

// Swaps the last-wins `set` records between <keyA> and <keyB> (preserving value,
// quoted flags, and optional parsed integers). Returns false if neither key has
// an active `set` record. If only one exists, moves it to the other key.
inline bool swapSetRecords(SaveScript& script,
                           std::string_view keyA,
                           std::string_view keyB) {
    const std::string_view trimmedA = detail::trimAscii(keyA);
    const std::string_view trimmedB = detail::trimAscii(keyB);
    require(!trimmedA.empty() && !trimmedB.empty(), "set key must not be empty");
    for (unsigned char c : trimmedA) {
        require(c > 0x20u && c != 0x7Fu,
                "set key must not contain whitespace or control characters");
    }
    for (unsigned char c : trimmedB) {
        require(c > 0x20u && c != 0x7Fu,
                "set key must not contain whitespace or control characters");
    }
    const auto matchesA = findSetRecords(script, trimmedA);
    const auto matchesB = findSetRecords(script, trimmedB);
    if (matchesA.empty() && matchesB.empty()) {
        return false;
    }
    if (trimmedA == trimmedB) {
        return true;
    }
    const std::optional<SetRecord> recA =
        matchesA.empty() ? std::nullopt : std::optional<SetRecord>(matchesA.back());
    const std::optional<SetRecord> recB =
        matchesB.empty() ? std::nullopt : std::optional<SetRecord>(matchesB.back());
    removeSetRecord(script, trimmedA);
    removeSetRecord(script, trimmedB);
    auto restore = [&script](std::string_view dstKey, const SetRecord& rec) {
        upsertSetRecord(script, dstKey, rec.value.text, rec.value.quoted);
        if (rec.setInt.has_value()) {
            for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
                if (it->kind == ScriptKind::set && it->args.size() == 2u &&
                    it->args[0].text == dstKey) {
                    it->setInt = rec.setInt;
                    break;
                }
            }
        }
    };
    if (recB.has_value()) {
        restore(trimmedA, *recB);
    }
    if (recA.has_value()) {
        restore(trimmedB, *recA);
    }
    return true;
}

// Toggles a boolean integer `set` record for <key>. If absent or 0, sets to 1;
// otherwise sets to 0. Returns the resulting boolean value.
inline bool toggleSetBool(SaveScript& script, std::string_view key) {
    const std::string_view trimmedKey = detail::trimAscii(key);
    require(!trimmedKey.empty(), "set key must not be empty");
    for (unsigned char c : trimmedKey) {
        require(c > 0x20u && c != 0x7Fu,
                "set key must not contain whitespace or control characters");
    }
    const auto cur = getLastSetInt(script, trimmedKey);
    const bool nextValue = (!cur.has_value() || *cur == 0);
    upsertSetInt(script, trimmedKey, nextValue ? 1 : 0, false);
    return nextValue;
}

// Replaces all `set` entries whose value text equals <oldValue> with <newValue>.
// Validates <newValue> before mutating entries so no partial update occurs.
// Updates setInt when <newValue> parses as a strict int32_t (clears otherwise).
// Returns the number of entries updated.
inline std::size_t replaceSetValue(SaveScript& script,
                                   std::string_view oldValue,
                                   std::string_view newValue) {
    if (oldValue == newValue) {
        return 0;
    }
    detail::validateNoLineBreakOrNull(newValue, "set replacement value contains illegal character");
    bool needsQuoteCheck = false;
    bool needsUnquotedCheck = false;
    for (const auto& entry : script.entries) {
        if (entry.kind != ScriptKind::set || entry.args.size() != 2u ||
            entry.args[1].text != oldValue) {
            continue;
        }
        if (entry.args[1].quoted) {
            needsQuoteCheck = true;
        } else {
            needsUnquotedCheck = true;
        }
    }
    if (!needsQuoteCheck && !needsUnquotedCheck) {
        return 0;
    }
    if (needsQuoteCheck) {
        for (unsigned char c : newValue) {
            require(c != '"', "set replacement value must not contain quotes");
        }
    }
    if (needsUnquotedCheck) {
        require(!newValue.empty(), "unquoted set replacement value must not be empty");
        for (unsigned char c : newValue) {
            require(c > 0x20u && c != 0x7Fu && c != '"',
                    "unquoted set replacement value contains illegal character");
        }
    }
    std::optional<std::int32_t> parsedInt;
    if (!newValue.empty()) {
        std::int32_t parsed = 0;
        const char* begin = newValue.data();
        const char* end = begin + newValue.size();
        const auto [ptr, ec] = std::from_chars(begin, end, parsed);
        if (ec == std::errc{} && ptr == end) {
            parsedInt = parsed;
        }
    }
    std::size_t replaced = 0;
    for (auto& entry : script.entries) {
        if (entry.kind != ScriptKind::set || entry.args.size() != 2u ||
            entry.args[1].text != oldValue) {
            continue;
        }
        entry.args[1].text = std::string(newValue);
        entry.setInt = parsedInt;
        ++replaced;
    }
    return replaced;
}

struct SetDiffEntry {
    std::string key;
    std::optional<std::string> baseValue;
    std::optional<std::string> otherValue;
};

// Compares active (last-wins) `set` records between <base> and <other>.
// Returns entries for keys that were added, removed, or changed value, sorted
// lexicographically by key for deterministic output.
inline std::vector<SetDiffEntry> diffSetRecords(const SaveScript& base,
                                                const SaveScript& other) {
    const auto baseList = listSetRecords(base);
    const auto otherList = listSetRecords(other);

    std::vector<SetDiffEntry> diffs;
    for (const auto& b : baseList) {
        std::optional<std::string> otherVal;
        for (const auto& o : otherList) {
            if (o.key == b.key) {
                otherVal = o.value.text;
                break;
            }
        }
        if (!otherVal.has_value() || *otherVal != b.value.text) {
            diffs.push_back({b.key, b.value.text, otherVal});
        }
    }
    for (const auto& o : otherList) {
        bool foundInBase = false;
        for (const auto& b : baseList) {
            if (b.key == o.key) {
                foundInBase = true;
                break;
            }
        }
        if (!foundInBase) {
            diffs.push_back({o.key, std::nullopt, o.value.text});
        }
    }
    std::sort(diffs.begin(), diffs.end(),
              [](const SetDiffEntry& a, const SetDiffEntry& b) {
                  return a.key < b.key;
              });
    return diffs;
}

// Merges active (last-wins) `set` records from <source> into <target>,
// preserving <target>'s `bind`, `layout`, and comment entries as well as
// each copied record's quoted flag and parsed `setInt`.
// When <overwriteExisting> is false, keys already present in <target> are kept.
// Returns the number of keys inserted or updated.
inline std::size_t mergeSetRecords(SaveScript& target,
                                   const SaveScript& source,
                                   bool overwriteExisting = true) {
    const auto sourceList = listSetRecords(source);
    std::size_t merged = 0;
    for (const auto& src : sourceList) {
        const auto existing = getLastSetValue(target, src.key);
        if (existing.has_value()) {
            if (!overwriteExisting || *existing == src.value.text) {
                continue;
            }
        }
        upsertSetRecord(target, src.key, src.value.text, src.value.quoted);
        if (src.setInt.has_value()) {
            for (auto it = target.entries.rbegin(); it != target.entries.rend(); ++it) {
                if (it->kind == ScriptKind::set && it->args.size() == 2u &&
                    it->args[0].text == src.key) {
                    it->setInt = src.setInt;
                    break;
                }
            }
        }
        ++merged;
    }
    return merged;
}

struct BindRecord {
    std::string key;
    std::string primaryCommand;
    std::string secondaryCommand;
};

inline std::vector<BindRecord> findBindRecords(const SaveScript& script, std::string_view key) {
    const std::string_view trimmed = detail::trimAscii(key);
    std::vector<BindRecord> matches;
    if (trimmed.empty()) {
        return matches;
    }
    for (const auto& entry : script.entries) {
        if (entry.kind == ScriptKind::bind && entry.args.size() == 3u &&
            entry.args[0].text == trimmed) {
            matches.push_back({entry.args[0].text, entry.args[1].text, entry.args[2].text});
        }
    }
    return matches;
}

inline std::optional<BindRecord> getLastBindRecord(const SaveScript& script, std::string_view key) {
    const auto matches = findBindRecords(script, key);
    if (matches.empty()) {
        return std::nullopt;
    }
    return matches.back();
}

// Returns all unique bind records in script order using last-wins semantics per key.
inline std::vector<BindRecord> listBindRecords(const SaveScript& script) {
    std::vector<BindRecord> result;
    for (const auto& entry : script.entries) {
        if (entry.kind != ScriptKind::bind || entry.args.size() != 3u) {
            continue;
        }
        bool updated = false;
        for (auto& existing : result) {
            if (existing.key == entry.args[0].text) {
                existing.primaryCommand = entry.args[1].text;
                existing.secondaryCommand = entry.args[2].text;
                updated = true;
                break;
            }
        }
        if (!updated) {
            result.push_back({entry.args[0].text, entry.args[1].text, entry.args[2].text});
        }
    }
    return result;
}

inline void upsertBindRecord(SaveScript& script,
                             std::string_view key,
                             std::string_view primaryCommand,
                             std::string_view secondaryCommand = {},
                             bool quoted = true) {
    const std::string_view trimmedKey = detail::trimAscii(key);
    require(!trimmedKey.empty(), "bind key must not be empty");
    for (unsigned char c : trimmedKey) {
        require(c > 0x20u && c != 0x7Fu,
                "bind key must not contain whitespace or control characters");
    }
    auto validateCmd = [quoted](std::string_view cmd, const char* label) {
        detail::validateNoLineBreakOrNull(cmd, label);
        if (quoted) {
            for (unsigned char c : cmd) {
                require(c != '"', "bind command must not contain quotes");
            }
        }
    };
    validateCmd(primaryCommand, "bind primary command contains illegal character");
    validateCmd(secondaryCommand, "bind secondary command contains illegal character");

    // Update the last matching `bind` entry to match last-wins semantics.
    for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
        if (it->kind == ScriptKind::bind && it->args.size() == 3u &&
            it->args[0].text == trimmedKey) {
            it->args[1].text = std::string(primaryCommand);
            it->args[1].quoted = quoted;
            it->args[2].text = std::string(secondaryCommand);
            it->args[2].quoted = quoted;
            return;
        }
    }
    ScriptEntry e;
    e.kind = ScriptKind::bind;
    e.line = script.entries.size() + 1u;
    e.command = "bind";
    e.args.push_back({std::string(trimmedKey), false});
    e.args.push_back({std::string(primaryCommand), quoted});
    e.args.push_back({std::string(secondaryCommand), quoted});
    script.entries.push_back(std::move(e));
}

inline bool removeBindRecord(SaveScript& script, std::string_view key) {
    const std::string_view trimmed = detail::trimAscii(key);
    if (trimmed.empty()) {
        return false;
    }
    const std::size_t before = script.entries.size();
    script.entries.erase(
        std::remove_if(script.entries.begin(), script.entries.end(),
                       [trimmed](const ScriptEntry& entry) {
                           return entry.kind == ScriptKind::bind &&
                                  entry.args.size() == 3u &&
                                  entry.args[0].text == trimmed;
                       }),
        script.entries.end());
    return script.entries.size() != before;
}

// Removes all `bind` records while preserving `set`, `layout`, and comments.
inline std::size_t removeAllBindRecords(SaveScript& script) {
    const std::size_t before = script.entries.size();
    script.entries.erase(
        std::remove_if(script.entries.begin(), script.entries.end(),
                       [](const ScriptEntry& entry) {
                           return entry.kind == ScriptKind::bind;
                       }),
        script.entries.end());
    return before - script.entries.size();
}

// Removes all bindings referencing <command> (primary or secondary).
// When only the primary slot matches and a secondary command exists, the
// secondary command is promoted to primary. Entries left with both slots empty
// are erased. Returns the number of bind entries modified or removed.
inline std::size_t removeBindsForCommand(SaveScript& script, std::string_view command) {
    const std::string_view trimmed = detail::trimAscii(command);
    if (trimmed.empty()) {
        return 0;
    }
    command = trimmed;
    std::size_t changed = 0;
    std::vector<ScriptEntry> kept;
    kept.reserve(script.entries.size());
    for (auto& entry : script.entries) {
        if (entry.kind != ScriptKind::bind || entry.args.size() != 3u) {
            kept.push_back(std::move(entry));
            continue;
        }
        const bool matchPrimary = (entry.args[1].text == command);
        const bool matchSecondary = (entry.args[2].text == command);
        if (!matchPrimary && !matchSecondary) {
            kept.push_back(std::move(entry));
            continue;
        }
        ++changed;
        if (matchPrimary && matchSecondary) {
            continue;
        }
        if (matchPrimary) {
            if (entry.args[2].text.empty()) {
                continue;
            }
            entry.args[1] = std::move(entry.args[2]);
            entry.args[2] = {std::string{}, entry.args[1].quoted};
            kept.push_back(std::move(entry));
        } else {
            if (entry.args[1].text.empty()) {
                continue;
            }
            entry.args[2].text.clear();
            kept.push_back(std::move(entry));
        }
    }
    script.entries = std::move(kept);
    return changed;
}

// Returns all unique keys bound to <command> (primary or secondary) using
// last-wins semantics per key.
inline std::vector<std::string> findBindKeysForCommand(const SaveScript& script,
                                                       std::string_view command) {
    const std::string_view trimmed = detail::trimAscii(command);
    std::vector<std::string> keys;
    if (trimmed.empty()) {
        return keys;
    }
    for (const auto& bind : listBindRecords(script)) {
        if (bind.primaryCommand == trimmed || bind.secondaryCommand == trimmed) {
            keys.push_back(bind.key);
        }
    }
    return keys;
}

// Returns true if any active (last-wins) bind record references <command>
// as its primary or secondary command.
inline bool isCommandBound(const SaveScript& script, std::string_view command) {
    const std::string_view trimmed = detail::trimAscii(command);
    if (trimmed.empty()) {
        return false;
    }
    for (const auto& bind : listBindRecords(script)) {
        if (bind.primaryCommand == trimmed || bind.secondaryCommand == trimmed) {
            return true;
        }
    }
    return false;
}

// Returns the number of active (last-wins) bind records that reference
// <command> as their primary or secondary command.
inline std::size_t countBindsForCommand(const SaveScript& script, std::string_view command) {
    const std::string_view trimmed = detail::trimAscii(command);
    if (trimmed.empty()) {
        return 0;
    }
    std::size_t count = 0;
    for (const auto& bind : listBindRecords(script)) {
        if (bind.primaryCommand == trimmed || bind.secondaryCommand == trimmed) {
            ++count;
        }
    }
    return count;
}

// Returns all unique non-empty commands referenced by active (last-wins) bind
// records (primary or secondary), preserving first-seen order.
inline std::vector<std::string> listBindCommands(const SaveScript& script) {
    std::vector<std::string> commands;
    auto pushUnique = [&commands](const std::string& cmd) {
        if (cmd.empty()) {
            return;
        }
        if (std::find(commands.begin(), commands.end(), cmd) == commands.end()) {
            commands.push_back(cmd);
        }
    };
    for (const auto& bind : listBindRecords(script)) {
        pushUnique(bind.primaryCommand);
        pushUnique(bind.secondaryCommand);
    }
    return commands;
}

// Clears the secondary command slot of the last-wins bind record for <key>.
// Returns false if <key> has no binding or its secondary command is already empty.
inline bool clearSecondaryBind(SaveScript& script, std::string_view key) {
    const std::string_view trimmed = detail::trimAscii(key);
    if (trimmed.empty()) {
        return false;
    }
    for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
        if (it->kind == ScriptKind::bind && it->args.size() == 3u &&
            it->args[0].text == trimmed) {
            if (it->args[2].text.empty()) {
                return false;
            }
            it->args[2].text.clear();
            return true;
        }
    }
    return false;
}

// Returns true if the active (last-wins) bind record for <key> has a non-empty
// secondary command.
inline bool hasSecondaryBind(const SaveScript& script, std::string_view key) {
    const std::string_view trimmed = detail::trimAscii(key);
    if (trimmed.empty()) {
        return false;
    }
    const auto rec = getLastBindRecord(script, trimmed);
    return rec.has_value() && !rec->secondaryCommand.empty();
}

// Updates only the secondary command slot of the last-wins bind record for <key>.
// Returns false if <key> is empty or has no binding. Validates <secondaryCommand>
// against line breaks, NUL, and quotes (when the existing slot is quoted).
inline bool setSecondaryBind(SaveScript& script,
                             std::string_view key,
                             std::string_view secondaryCommand) {
    const std::string_view trimmed = detail::trimAscii(key);
    if (trimmed.empty()) {
        return false;
    }
    detail::validateNoLineBreakOrNull(secondaryCommand,
                                      "bind secondary command contains illegal character");
    for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
        if (it->kind == ScriptKind::bind && it->args.size() == 3u &&
            it->args[0].text == trimmed) {
            if (it->args[2].quoted) {
                for (unsigned char c : secondaryCommand) {
                    require(c != '"', "bind secondary command must not contain quotes");
                }
            }
            it->args[2].text = std::string(secondaryCommand);
            return true;
        }
    }
    return false;
}

// Promotes the secondary command slot of the last-wins bind record for <key> to
// the primary slot and clears the secondary slot. Returns false if <key> is empty,
// has no binding, or has an empty secondary command.
inline bool promoteSecondaryBind(SaveScript& script, std::string_view key) {
    const std::string_view trimmed = detail::trimAscii(key);
    if (trimmed.empty()) {
        return false;
    }
    for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
        if (it->kind == ScriptKind::bind && it->args.size() == 3u &&
            it->args[0].text == trimmed) {
            if (it->args[2].text.empty()) {
                return false;
            }
            it->args[1].text = std::move(it->args[2].text);
            it->args[2].text.clear();
            return true;
        }
    }
    return false;
}

// Replaces all occurrences of <oldCommand> with <newCommand> across bind
// primary and secondary command slots. Returns the number of slots updated.
// Validates <newCommand> before mutating entries so no partial update occurs.
inline std::size_t replaceBindCommand(SaveScript& script,
                                      std::string_view oldCommand,
                                      std::string_view newCommand) {
    const std::string_view trimmedOld = detail::trimAscii(oldCommand);
    if (trimmedOld.empty()) {
        return 0;
    }
    const std::string_view trimmedNew = detail::trimAscii(newCommand);
    require(!trimmedNew.empty(), "bind replacement command must not be empty");
    detail::validateNoLineBreakOrNull(trimmedNew,
                                      "bind replacement command contains illegal character");
    if (trimmedOld == trimmedNew) {
        return 0;
    }
    bool needsQuoteCheck = false;
    for (const auto& entry : script.entries) {
        if (entry.kind != ScriptKind::bind || entry.args.size() != 3u) {
            continue;
        }
        if ((entry.args[1].text == trimmedOld && entry.args[1].quoted) ||
            (entry.args[2].text == trimmedOld && entry.args[2].quoted)) {
            needsQuoteCheck = true;
            break;
        }
    }
    if (needsQuoteCheck) {
        for (unsigned char c : trimmedNew) {
            require(c != '"', "bind replacement command must not contain quotes");
        }
    }
    std::size_t replaced = 0;
    for (auto& entry : script.entries) {
        if (entry.kind != ScriptKind::bind || entry.args.size() != 3u) {
            continue;
        }
        if (entry.args[1].text == trimmedOld) {
            entry.args[1].text = std::string(trimmedNew);
            ++replaced;
        }
        if (entry.args[2].text == trimmedOld) {
            entry.args[2].text = std::string(trimmedNew);
            ++replaced;
        }
    }
    return replaced;
}

// Moves the last-wins binding from <oldKey> to <newKey>.
// Returns false if <oldKey> has no binding. If <oldKey> == <newKey> and exists,
// returns true without modifying entries. Validates both key names.
inline bool remapBindKey(SaveScript& script,
                         std::string_view oldKey,
                         std::string_view newKey) {
    const std::string_view trimmedOld = detail::trimAscii(oldKey);
    const std::string_view trimmedNew = detail::trimAscii(newKey);
    require(!trimmedOld.empty() && !trimmedNew.empty(), "bind key must not be empty");
    for (unsigned char c : trimmedOld) {
        require(c > 0x20u && c != 0x7Fu,
                "bind key must not contain whitespace or control characters");
    }
    for (unsigned char c : trimmedNew) {
        require(c > 0x20u && c != 0x7Fu,
                "bind key must not contain whitespace or control characters");
    }
    const auto existing = getLastBindRecord(script, trimmedOld);
    if (!existing.has_value()) {
        return false;
    }
    if (trimmedOld == trimmedNew) {
        return true;
    }
    removeBindRecord(script, trimmedOld);
    upsertBindRecord(script, trimmedNew, existing->primaryCommand, existing->secondaryCommand, true);
    return true;
}

// Returns the number of unique active bind records using last-wins semantics.
inline std::size_t countBindRecords(const SaveScript& script) {
    return listBindRecords(script).size();
}

// Returns true if <key> has an active bind record.
inline bool hasBindKey(const SaveScript& script, std::string_view key) {
    const std::string_view trimmed = detail::trimAscii(key);
    if (trimmed.empty()) {
        return false;
    }
    return getLastBindRecord(script, trimmed).has_value();
}

// Copies the last-wins binding from <srcKey> to <dstKey>.
// Returns false if <srcKey> has no binding. If <srcKey> == <dstKey> and bound,
// returns true without modifying entries. Validates both key names.
inline bool copyBindKey(SaveScript& script,
                        std::string_view srcKey,
                        std::string_view dstKey) {
    const std::string_view trimmedSrc = detail::trimAscii(srcKey);
    const std::string_view trimmedDst = detail::trimAscii(dstKey);
    require(!trimmedSrc.empty() && !trimmedDst.empty(), "bind key must not be empty");
    for (unsigned char c : trimmedSrc) {
        require(c > 0x20u && c != 0x7Fu,
                "bind key must not contain whitespace or control characters");
    }
    for (unsigned char c : trimmedDst) {
        require(c > 0x20u && c != 0x7Fu,
                "bind key must not contain whitespace or control characters");
    }
    const auto existing = getLastBindRecord(script, trimmedSrc);
    if (!existing.has_value()) {
        return false;
    }
    if (trimmedSrc == trimmedDst) {
        return true;
    }
    upsertBindRecord(script, trimmedDst, existing->primaryCommand, existing->secondaryCommand, true);
    return true;
}

// Swaps the last-wins bindings between <keyA> and <keyB>.
// Returns false if neither key has a binding. If only one key is bound, moves
// it to the other key. If <keyA> == <keyB> and bound, returns true without
// modifying entries. Validates both key names.
inline bool swapBindKeys(SaveScript& script,
                         std::string_view keyA,
                         std::string_view keyB) {
    const std::string_view trimmedA = detail::trimAscii(keyA);
    const std::string_view trimmedB = detail::trimAscii(keyB);
    require(!trimmedA.empty() && !trimmedB.empty(), "bind key must not be empty");
    for (unsigned char c : trimmedA) {
        require(c > 0x20u && c != 0x7Fu,
                "bind key must not contain whitespace or control characters");
    }
    for (unsigned char c : trimmedB) {
        require(c > 0x20u && c != 0x7Fu,
                "bind key must not contain whitespace or control characters");
    }
    const auto bindA = getLastBindRecord(script, trimmedA);
    const auto bindB = getLastBindRecord(script, trimmedB);
    if (!bindA.has_value() && !bindB.has_value()) {
        return false;
    }
    if (trimmedA == trimmedB) {
        return true;
    }
    removeBindRecord(script, trimmedA);
    removeBindRecord(script, trimmedB);
    if (bindB.has_value()) {
        upsertBindRecord(script, trimmedA, bindB->primaryCommand, bindB->secondaryCommand, true);
    }
    if (bindA.has_value()) {
        upsertBindRecord(script, trimmedB, bindA->primaryCommand, bindA->secondaryCommand, true);
    }
    return true;
}

struct BindDiffEntry {
    std::string key;
    std::optional<BindRecord> baseRecord;
    std::optional<BindRecord> otherRecord;
};

// Compares active (last-wins) `bind` records between <base> and <other>.
// Returns entries for keys that were added, removed, or changed primary/secondary
// command, sorted lexicographically by key for deterministic output.
inline std::vector<BindDiffEntry> diffBindRecords(const SaveScript& base,
                                                  const SaveScript& other) {
    const auto baseList = listBindRecords(base);
    const auto otherList = listBindRecords(other);

    std::vector<BindDiffEntry> diffs;
    for (const auto& b : baseList) {
        std::optional<BindRecord> otherRec;
        for (const auto& o : otherList) {
            if (o.key == b.key) {
                otherRec = o;
                break;
            }
        }
        if (!otherRec.has_value() ||
            otherRec->primaryCommand != b.primaryCommand ||
            otherRec->secondaryCommand != b.secondaryCommand) {
            diffs.push_back({b.key, b, otherRec});
        }
    }
    for (const auto& o : otherList) {
        bool foundInBase = false;
        for (const auto& b : baseList) {
            if (b.key == o.key) {
                foundInBase = true;
                break;
            }
        }
        if (!foundInBase) {
            diffs.push_back({o.key, std::nullopt, o});
        }
    }
    std::sort(diffs.begin(), diffs.end(),
              [](const BindDiffEntry& a, const BindDiffEntry& b) {
                  return a.key < b.key;
              });
    return diffs;
}

// Merges active (last-wins) `bind` records from <source> into <target>,
// preserving <target>'s `set`, `layout`, and comment entries.
// When <overwriteExisting> is false, keys already bound in <target> are kept.
// Returns the number of keys inserted or updated.
inline std::size_t mergeBindRecords(SaveScript& target,
                                    const SaveScript& source,
                                    bool overwriteExisting = true) {
    const auto sourceList = listBindRecords(source);
    std::size_t merged = 0;
    for (const auto& src : sourceList) {
        const auto existing = getLastBindRecord(target, src.key);
        if (existing.has_value()) {
            if (!overwriteExisting ||
                (existing->primaryCommand == src.primaryCommand &&
                 existing->secondaryCommand == src.secondaryCommand)) {
                continue;
            }
        }
        upsertBindRecord(target, src.key, src.primaryCommand, src.secondaryCommand, true);
        ++merged;
    }
    return merged;
}

// ---------------------------------------------------------------------------
// Layout Directive Helpers (layout <mode> <target> <screenRef>)
// Binary / string citations (_local_disasm/strings_gameplay.txt):
//   0x005F0269  "layout s screen:mainmenu mainmenu.scr"
//   0x005F04D4  "layout s screen:credit_screen screens.scr:credits"
//   0x005F1200  "layout h create_hunter screens.scr:confirmdeletehunter"
//   0x005F5FD4  "layout s screen:loading_screen screens.scr:loadingscreen"
//   0x005F6158  "layout s screen:mission_select screens.scr:choosemission"
//   0x005F8900  "layout s screen:create_hunter screens.scr:createhunter"
//   0x005FAFB4  "layout s gameinfo screens.scr:trophyroominfo"
//   0x005FC6C4  "layout s screen:dinopedia_screen screens.scr:dinopedia"
// ---------------------------------------------------------------------------

struct LayoutRecord {
    std::string mode;      // e.g. "s" (show) or "h" (hide)
    std::string target;    // e.g. "screen:mainmenu" or "gameinfo"
    std::string screenRef; // e.g. "mainmenu.scr" or "screens.scr:credits"
};

inline std::vector<LayoutRecord> findLayoutRecords(const SaveScript& script,
                                                   std::string_view target) {
    const std::string_view trimmed = detail::trimAscii(target);
    std::vector<LayoutRecord> matches;
    if (trimmed.empty()) {
        return matches;
    }
    for (const auto& entry : script.entries) {
        if (entry.kind == ScriptKind::layout && entry.args.size() == 3u &&
            entry.args[1].text == trimmed) {
            matches.push_back({entry.args[0].text, entry.args[1].text, entry.args[2].text});
        }
    }
    return matches;
}

inline std::optional<LayoutRecord> getLastLayoutRecord(const SaveScript& script,
                                                       std::string_view target) {
    const auto matches = findLayoutRecords(script, target);
    if (matches.empty()) {
        return std::nullopt;
    }
    return matches.back();
}

// Returns all unique layout records in script order using last-wins semantics per target.
inline std::vector<LayoutRecord> listLayoutRecords(const SaveScript& script) {
    std::vector<LayoutRecord> result;
    for (const auto& entry : script.entries) {
        if (entry.kind != ScriptKind::layout || entry.args.size() != 3u) {
            continue;
        }
        bool updated = false;
        for (auto& existing : result) {
            if (existing.target == entry.args[1].text) {
                existing.mode = entry.args[0].text;
                existing.screenRef = entry.args[2].text;
                updated = true;
                break;
            }
        }
        if (!updated) {
            result.push_back({entry.args[0].text, entry.args[1].text, entry.args[2].text});
        }
    }
    return result;
}

inline std::size_t countLayoutRecords(const SaveScript& script) {
    return listLayoutRecords(script).size();
}

inline bool hasLayoutTarget(const SaveScript& script, std::string_view target) {
    return getLastLayoutRecord(script, target).has_value();
}

// Returns unique active layout targets whose last-wins record uses <mode>.
inline std::vector<std::string> findLayoutTargetsForMode(const SaveScript& script,
                                                         std::string_view mode) {
    const std::string_view trimmed = detail::trimAscii(mode);
    std::vector<std::string> result;
    if (trimmed.empty()) {
        return result;
    }
    for (const auto& rec : listLayoutRecords(script)) {
        if (rec.mode == trimmed) {
            result.push_back(rec.target);
        }
    }
    return result;
}

// Returns unique active layout targets whose last-wins record references <screenRef>.
inline std::vector<std::string> findLayoutTargetsForScreenRef(const SaveScript& script,
                                                              std::string_view screenRef) {
    const std::string_view trimmed = detail::trimAscii(screenRef);
    std::vector<std::string> result;
    if (trimmed.empty()) {
        return result;
    }
    for (const auto& rec : listLayoutRecords(script)) {
        if (rec.screenRef == trimmed) {
            result.push_back(rec.target);
        }
    }
    return result;
}

inline void upsertLayoutRecord(SaveScript& script,
                               std::string_view mode,
                               std::string_view target,
                               std::string_view screenRef,
                               bool quoted = false) {
    const std::string_view trimmedMode = detail::trimAscii(mode);
    const std::string_view trimmedTarget = detail::trimAscii(target);
    const std::string_view trimmedScreenRef = detail::trimAscii(screenRef);
    require(!trimmedMode.empty(), "layout mode must not be empty");
    for (unsigned char c : trimmedMode) {
        require(c > 0x20u && c != 0x7Fu,
                "layout mode must not contain whitespace or control characters");
    }
    auto validateToken = [quoted](std::string_view token, const char* emptyMsg, const char* badMsg) {
        require(!token.empty(), emptyMsg);
        detail::validateNoLineBreakOrNull(token, badMsg);
        if (quoted) {
            for (unsigned char c : token) {
                require(c != '"', badMsg);
            }
        } else {
            for (unsigned char c : token) {
                require(c > 0x20u && c != 0x7Fu, badMsg);
            }
        }
    };
    validateToken(trimmedTarget, "layout target must not be empty",
                  "layout target contains illegal character");
    validateToken(trimmedScreenRef, "layout screenRef must not be empty",
                  "layout screenRef contains illegal character");

    // Update the last matching `layout` entry by target to match last-wins semantics.
    for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
        if (it->kind == ScriptKind::layout && it->args.size() == 3u &&
            it->args[1].text == trimmedTarget) {
            it->args[0].text = std::string(trimmedMode);
            it->args[0].quoted = false;
            it->args[1].text = std::string(trimmedTarget);
            it->args[1].quoted = quoted;
            it->args[2].text = std::string(trimmedScreenRef);
            it->args[2].quoted = quoted;
            return;
        }
    }
    ScriptEntry e;
    e.kind = ScriptKind::layout;
    e.line = script.entries.size() + 1u;
    e.command = "layout";
    e.args.push_back({std::string(trimmedMode), false});
    e.args.push_back({std::string(trimmedTarget), quoted});
    e.args.push_back({std::string(trimmedScreenRef), quoted});
    script.entries.push_back(std::move(e));
}

inline bool removeLayoutRecord(SaveScript& script, std::string_view target) {
    const std::string_view trimmed = detail::trimAscii(target);
    if (trimmed.empty()) {
        return false;
    }
    const std::size_t before = script.entries.size();
    script.entries.erase(
        std::remove_if(script.entries.begin(), script.entries.end(),
                       [trimmed](const ScriptEntry& entry) {
                           return entry.kind == ScriptKind::layout &&
                                  entry.args.size() == 3u &&
                                  entry.args[1].text == trimmed;
                       }),
        script.entries.end());
    return script.entries.size() != before;
}

// Updates the mode of the last matching `layout` record for <target> while
// preserving its screenRef and quoting style. Returns false if target not found.
inline bool setLayoutMode(SaveScript& script,
                          std::string_view target,
                          std::string_view newMode) {
    const std::string_view trimmedTarget = detail::trimAscii(target);
    const std::string_view trimmedMode = detail::trimAscii(newMode);
    require(!trimmedTarget.empty(), "layout target must not be empty");
    require(!trimmedMode.empty(), "layout mode must not be empty");
    for (char c : trimmedMode) {
        const unsigned char uc = static_cast<unsigned char>(c);
        require(uc > 0x20u && uc < 0x7Fu && c != '"',
                "layout mode must not contain whitespace or control characters");
    }
    for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
        if (it->kind == ScriptKind::layout && it->args.size() == 3u &&
            it->args[1].text == trimmedTarget) {
            it->args[0].text = std::string(trimmedMode);
            it->args[0].quoted = false;
            return true;
        }
    }
    return false;
}

// Returns unique active layout modes in script order (last-wins per target).
inline std::vector<std::string> findLayoutModes(const SaveScript& script) {
    std::vector<std::string> result;
    for (const auto& rec : listLayoutRecords(script)) {
        if (std::find(result.begin(), result.end(), rec.mode) == result.end()) {
            result.push_back(rec.mode);
        }
    }
    return result;
}

// Returns unique active layout screenRefs in script order (last-wins per target).
inline std::vector<std::string> findLayoutScreenRefs(const SaveScript& script) {
    std::vector<std::string> result;
    for (const auto& rec : listLayoutRecords(script)) {
        if (std::find(result.begin(), result.end(), rec.screenRef) == result.end()) {
            result.push_back(rec.screenRef);
        }
    }
    return result;
}

// Updates the screenRef of the last matching `layout` record for <target> while
// preserving its mode. Returns false if target not found.
inline bool setLayoutScreenRef(SaveScript& script,
                               std::string_view target,
                               std::string_view newScreenRef,
                               bool quoted = false) {
    const std::string_view trimmedTarget = detail::trimAscii(target);
    const std::string_view trimmedScreenRef = detail::trimAscii(newScreenRef);
    require(!trimmedTarget.empty(), "layout target must not be empty");
    require(!trimmedScreenRef.empty(), "layout screenRef must not be empty");
    detail::validateNoLineBreakOrNull(trimmedScreenRef,
                                      "layout screenRef contains illegal character");
    if (quoted) {
        for (unsigned char c : trimmedScreenRef) {
            require(c != '"', "layout screenRef contains illegal character");
        }
    } else {
        for (unsigned char c : trimmedScreenRef) {
            require(c > 0x20u && c != 0x7Fu,
                    "layout screenRef contains illegal character");
        }
    }
    for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
        if (it->kind == ScriptKind::layout && it->args.size() == 3u &&
            it->args[1].text == trimmedTarget) {
            it->args[2].text = std::string(trimmedScreenRef);
            it->args[2].quoted = quoted;
            return true;
        }
    }
    return false;
}

// Copies the last-wins `layout` record for <sourceTarget> to <destTarget>,
// preserving mode, screenRef, and quoting style. Returns false if source not found.
inline bool copyLayoutRecord(SaveScript& script,
                             std::string_view sourceTarget,
                             std::string_view destTarget) {
    const std::string_view trimmedSource = detail::trimAscii(sourceTarget);
    const std::string_view trimmedDest = detail::trimAscii(destTarget);
    require(!trimmedSource.empty(), "layout source target must not be empty");
    require(!trimmedDest.empty(), "layout destination target must not be empty");
    const auto src = getLastLayoutRecord(script, trimmedSource);
    if (!src.has_value()) {
        return false;
    }
    bool quoted = false;
    for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
        if (it->kind == ScriptKind::layout && it->args.size() == 3u &&
            it->args[1].text == trimmedSource) {
            quoted = it->args[1].quoted || it->args[2].quoted;
            break;
        }
    }
    upsertLayoutRecord(script, src->mode, trimmedDest, src->screenRef, quoted);
    return true;
}

// Moves the last-wins `layout` record from <oldTarget> to <newTarget>,
// preserving mode, screenRef, and quoting style. Returns false if <oldTarget>
// has no layout record. If <oldTarget> == <newTarget> and exists, returns true
// without modifying entries. Validates both target names.
inline bool remapLayoutTarget(SaveScript& script,
                              std::string_view oldTarget,
                              std::string_view newTarget) {
    const std::string_view trimmedOld = detail::trimAscii(oldTarget);
    const std::string_view trimmedNew = detail::trimAscii(newTarget);
    require(!trimmedOld.empty() && !trimmedNew.empty(), "layout target must not be empty");
    for (unsigned char c : trimmedOld) {
        require(c > 0x20u && c != 0x7Fu && c != '"',
                "layout target contains illegal character");
    }
    for (unsigned char c : trimmedNew) {
        require(c > 0x20u && c != 0x7Fu && c != '"',
                "layout target contains illegal character");
    }
    const auto existing = getLastLayoutRecord(script, trimmedOld);
    if (!existing.has_value()) {
        return false;
    }
    if (trimmedOld == trimmedNew) {
        return true;
    }
    bool quoted = false;
    for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
        if (it->kind == ScriptKind::layout && it->args.size() == 3u &&
            it->args[1].text == trimmedOld) {
            quoted = it->args[1].quoted || it->args[2].quoted;
            break;
        }
    }
    removeLayoutRecord(script, trimmedOld);
    upsertLayoutRecord(script, existing->mode, trimmedNew, existing->screenRef, quoted);
    return true;
}

// Swaps the last-wins `layout` records between <targetA> and <targetB>,
// preserving each record's mode, screenRef, and quoting style. Returns false if
// neither target has a layout record. If only one exists, moves it to the other
// target. If <targetA> == <targetB> and exists, returns true without modifying
// entries. Validates both target names.
inline bool swapLayoutTargets(SaveScript& script,
                              std::string_view targetA,
                              std::string_view targetB) {
    const std::string_view trimmedA = detail::trimAscii(targetA);
    const std::string_view trimmedB = detail::trimAscii(targetB);
    require(!trimmedA.empty() && !trimmedB.empty(), "layout target must not be empty");
    for (unsigned char c : trimmedA) {
        require(c > 0x20u && c != 0x7Fu && c != '"',
                "layout target contains illegal character");
    }
    for (unsigned char c : trimmedB) {
        require(c > 0x20u && c != 0x7Fu && c != '"',
                "layout target contains illegal character");
    }
    const auto layoutA = getLastLayoutRecord(script, trimmedA);
    const auto layoutB = getLastLayoutRecord(script, trimmedB);
    if (!layoutA.has_value() && !layoutB.has_value()) {
        return false;
    }
    if (trimmedA == trimmedB) {
        return true;
    }
    auto findQuoted = [&script](std::string_view target) {
        for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
            if (it->kind == ScriptKind::layout && it->args.size() == 3u &&
                it->args[1].text == target) {
                return it->args[1].quoted || it->args[2].quoted;
            }
        }
        return false;
    };
    const bool quotedA = layoutA.has_value() ? findQuoted(trimmedA) : false;
    const bool quotedB = layoutB.has_value() ? findQuoted(trimmedB) : false;
    removeLayoutRecord(script, trimmedA);
    removeLayoutRecord(script, trimmedB);
    if (layoutB.has_value()) {
        upsertLayoutRecord(script, layoutB->mode, trimmedA, layoutB->screenRef, quotedB);
    }
    if (layoutA.has_value()) {
        upsertLayoutRecord(script, layoutA->mode, trimmedB, layoutA->screenRef, quotedA);
    }
    return true;
}

// Returns true if any active (last-wins) `layout` record references <screenRef>.
inline bool isScreenRefUsed(const SaveScript& script, std::string_view screenRef) {
    const std::string_view trimmed = detail::trimAscii(screenRef);
    if (trimmed.empty()) {
        return false;
    }
    for (const auto& rec : listLayoutRecords(script)) {
        if (rec.screenRef == trimmed) {
            return true;
        }
    }
    return false;
}

// Returns the number of active (last-wins) `layout` records referencing <screenRef>.
inline std::size_t countLayoutsForScreenRef(const SaveScript& script,
                                            std::string_view screenRef) {
    const std::string_view trimmed = detail::trimAscii(screenRef);
    if (trimmed.empty()) {
        return 0;
    }
    std::size_t count = 0;
    for (const auto& rec : listLayoutRecords(script)) {
        if (rec.screenRef == trimmed) {
            ++count;
        }
    }
    return count;
}

// Returns the number of active (last-wins) `layout` records matching <mode>.
inline std::size_t countLayoutsForMode(const SaveScript& script,
                                       std::string_view mode) {
    const std::string_view trimmed = detail::trimAscii(mode);
    if (trimmed.empty()) {
        return 0;
    }
    std::size_t count = 0;
    for (const auto& rec : listLayoutRecords(script)) {
        if (rec.mode == trimmed) {
            ++count;
        }
    }
    return count;
}

// Replaces all occurrences of <oldScreenRef> with <newScreenRef> across
// `layout` records, preserving mode and target. Validates <newScreenRef>.
// Returns the number of entries updated.
inline std::size_t replaceLayoutScreenRef(SaveScript& script,
                                          std::string_view oldScreenRef,
                                          std::string_view newScreenRef,
                                          bool quoted = false) {
    const std::string_view trimmedOld = detail::trimAscii(oldScreenRef);
    const std::string_view trimmedNew = detail::trimAscii(newScreenRef);
    require(!trimmedOld.empty(), "layout old screenRef must not be empty");
    require(!trimmedNew.empty(), "layout new screenRef must not be empty");
    detail::validateNoLineBreakOrNull(trimmedNew,
                                      "layout screenRef contains illegal character");
    if (quoted) {
        for (unsigned char c : trimmedNew) {
            require(c != '"', "layout screenRef contains illegal character");
        }
    } else {
        for (unsigned char c : trimmedNew) {
            require(c > 0x20u && c != 0x7Fu,
                    "layout screenRef contains illegal character");
        }
    }
    std::size_t updated = 0;
    for (auto& entry : script.entries) {
        if (entry.kind == ScriptKind::layout && entry.args.size() == 3u &&
            entry.args[2].text == trimmedOld) {
            entry.args[2].text = std::string(trimmedNew);
            entry.args[2].quoted = quoted;
            ++updated;
        }
    }
    return updated;
}

// Replaces all occurrences of <oldMode> with <newMode> across `layout` records,
// preserving target and screenRef. Validates <newMode>. Returns the number of
// entries updated.
inline std::size_t replaceLayoutMode(SaveScript& script,
                                     std::string_view oldMode,
                                     std::string_view newMode) {
    const std::string_view trimmedOld = detail::trimAscii(oldMode);
    const std::string_view trimmedNew = detail::trimAscii(newMode);
    require(!trimmedOld.empty(), "layout old mode must not be empty");
    require(!trimmedNew.empty(), "layout new mode must not be empty");
    for (unsigned char c : trimmedNew) {
        require(c > 0x20u && c != 0x7Fu && c != '"',
                "layout mode contains illegal character");
    }
    std::size_t updated = 0;
    for (auto& entry : script.entries) {
        if (entry.kind == ScriptKind::layout && entry.args.size() == 3u &&
            entry.args[0].text == trimmedOld) {
            entry.args[0].text = std::string(trimmedNew);
            entry.args[0].quoted = false;
            ++updated;
        }
    }
    return updated;
}

// Toggles the mode of the last-wins `layout` record for <target> between "s"
// (show) and "h" (hide), mirroring paired show/hide directives in the original
// binary (e.g. 0x005F108C / 0x005F10B8, 0x005FAFB4 / 0x005FAFE4).
// Returns false if <target> has no layout record or its mode is neither "s" nor "h".
inline bool toggleLayoutMode(SaveScript& script, std::string_view target) {
    const std::string_view trimmedTarget = detail::trimAscii(target);
    require(!trimmedTarget.empty(), "layout target must not be empty");
    for (auto it = script.entries.rbegin(); it != script.entries.rend(); ++it) {
        if (it->kind == ScriptKind::layout && it->args.size() == 3u &&
            it->args[1].text == trimmedTarget) {
            if (it->args[0].text == "s") {
                it->args[0].text = "h";
                it->args[0].quoted = false;
                return true;
            }
            if (it->args[0].text == "h") {
                it->args[0].text = "s";
                it->args[0].quoted = false;
                return true;
            }
            return false;
        }
    }
    return false;
}

// Removes all `layout` records matching <mode> while preserving other layouts,
// `set`, `bind`, and comments.
inline std::size_t removeLayoutsForMode(SaveScript& script,
                                        std::string_view mode) {
    const std::string_view trimmed = detail::trimAscii(mode);
    if (trimmed.empty()) {
        return 0;
    }
    const std::size_t before = script.entries.size();
    script.entries.erase(
        std::remove_if(script.entries.begin(), script.entries.end(),
                       [trimmed](const ScriptEntry& entry) {
                           return entry.kind == ScriptKind::layout &&
                                  entry.args.size() == 3u &&
                                  entry.args[0].text == trimmed;
                       }),
        script.entries.end());
    return before - script.entries.size();
}

// Removes all `layout` records referencing <screenRef> while preserving other
// layouts, `set`, `bind`, and comments.
inline std::size_t removeLayoutsForScreenRef(SaveScript& script,
                                             std::string_view screenRef) {
    const std::string_view trimmed = detail::trimAscii(screenRef);
    if (trimmed.empty()) {
        return 0;
    }
    const std::size_t before = script.entries.size();
    script.entries.erase(
        std::remove_if(script.entries.begin(), script.entries.end(),
                       [trimmed](const ScriptEntry& entry) {
                           return entry.kind == ScriptKind::layout &&
                                  entry.args.size() == 3u &&
                                  entry.args[2].text == trimmed;
                       }),
        script.entries.end());
    return before - script.entries.size();
}

// Removes all `layout` records while preserving `set`, `bind`, and comments.
inline std::size_t removeAllLayoutRecords(SaveScript& script) {
    const std::size_t before = script.entries.size();
    script.entries.erase(
        std::remove_if(script.entries.begin(), script.entries.end(),
                       [](const ScriptEntry& entry) {
                           return entry.kind == ScriptKind::layout;
                       }),
        script.entries.end());
    return before - script.entries.size();
}

struct LayoutDiffEntry {
    std::string target;
    std::optional<LayoutRecord> baseRecord;
    std::optional<LayoutRecord> otherRecord;
};

// Compares active (last-wins) `layout` records between <base> and <other>.
// Returns entries for targets that were added, removed, or changed mode/screenRef,
// sorted lexicographically by target for deterministic output.
inline std::vector<LayoutDiffEntry> diffLayoutRecords(const SaveScript& base,
                                                      const SaveScript& other) {
    const auto baseList = listLayoutRecords(base);
    const auto otherList = listLayoutRecords(other);

    std::vector<LayoutDiffEntry> diffs;
    for (const auto& b : baseList) {
        std::optional<LayoutRecord> otherRec;
        for (const auto& o : otherList) {
            if (o.target == b.target) {
                otherRec = o;
                break;
            }
        }
        if (!otherRec.has_value() ||
            otherRec->mode != b.mode ||
            otherRec->screenRef != b.screenRef) {
            diffs.push_back({b.target, b, otherRec});
        }
    }
    for (const auto& o : otherList) {
        bool foundInBase = false;
        for (const auto& b : baseList) {
            if (b.target == o.target) {
                foundInBase = true;
                break;
            }
        }
        if (!foundInBase) {
            diffs.push_back({o.target, std::nullopt, o});
        }
    }
    std::sort(diffs.begin(), diffs.end(),
              [](const LayoutDiffEntry& a, const LayoutDiffEntry& b) {
                  return a.target < b.target;
              });
    return diffs;
}

// Merges active (last-wins) `layout` records from <source> into <target>,
// preserving <target>'s `set`, `bind`, and comment entries as well as each
// copied record's screenRef quoted flag.
// When <overwriteExisting> is false, targets already present in <target> are kept.
// Returns the number of targets inserted or updated.
inline std::size_t mergeLayoutRecords(SaveScript& target,
                                      const SaveScript& source,
                                      bool overwriteExisting = true) {
    const auto sourceList = listLayoutRecords(source);
    std::size_t merged = 0;
    for (const auto& src : sourceList) {
        const auto existing = getLastLayoutRecord(target, src.target);
        if (existing.has_value()) {
            if (!overwriteExisting ||
                (existing->mode == src.mode && existing->screenRef == src.screenRef)) {
                continue;
            }
        }
        bool screenRefQuoted = false;
        for (auto it = source.entries.rbegin(); it != source.entries.rend(); ++it) {
            if (it->kind == ScriptKind::layout && it->args.size() == 3u &&
                it->args[1].text == src.target) {
                screenRefQuoted = it->args[2].quoted;
                break;
            }
        }
        upsertLayoutRecord(target, src.mode, src.target, src.screenRef, screenRefQuoted);
        ++merged;
    }
    return merged;
}

// ---------------------------------------------------------------------------
// Episode Marker Writer (ep11.dat..ep43.dat)
// Format verified in core/saves.hpp: single line with 5-letter ASCII token.
// ---------------------------------------------------------------------------

inline std::string serializeEpisodeMarker(const EpisodeMarker& marker) {
    require(marker.firstDigit >= 1 && marker.firstDigit <= 4, "episode firstDigit out of range 1..4");
    require(marker.secondDigit >= 1 && marker.secondDigit <= 3, "episode secondDigit out of range 1..3");
    require(marker.token.size() == 5u, "episode marker token must be 5 ASCII letters");
    for (char c : marker.token) {
        const bool isLetter = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        require(isLetter, "episode marker token must contain ASCII letters only");
    }
    // PLACEHOLDER: pending PrimalPrey.exe parity for exact 5-letter token encoding per episode.
    return marker.token + "\r\n";
}

inline std::string episodeBasename(int firstDigit, int secondDigit) {
    require(firstDigit >= 1 && firstDigit <= 4, "episode firstDigit out of range 1..4");
    require(secondDigit >= 1 && secondDigit <= 3, "episode secondDigit out of range 1..3");
    return "ep" + std::to_string(firstDigit) + std::to_string(secondDigit) + ".dat";
}

// ---------------------------------------------------------------------------
// Trophy Document Writer (trophies.txt)
// Observed 6-line format verified in core/saves.hpp (parseTrophies).
// ---------------------------------------------------------------------------

inline std::string serializeTrophyObserved(const TrophyObserved& obs) {
    // PLACEHOLDER: pending PrimalPrey.exe parity for exact semantics of header[0..2]
    // and rowValues[0..8] in trophies.txt.
    detail::validateTrophyWord(obs.firstWord,
                               "trophy row requires non-empty single-token firstWord");
    detail::validateTrophyWord(obs.secondWord,
                               "trophy row requires non-empty single-token secondWord");
    require(obs.firstWord.size() <= kMaxSaveInputBytes &&
                obs.secondWord.size() <= kMaxSaveInputBytes - obs.firstWord.size(),
            "serialized trophy document exceeds 1 MiB limit");
    std::ostringstream out;
    out << obs.header[0] << ' ' << obs.header[1] << ' ' << obs.header[2] << "\r\n";
    out << obs.rowPrefix << ' ' << obs.firstWord << ' ' << obs.secondWord;
    for (std::int32_t v : obs.rowValues) {
        out << ' ' << v;
    }
    out << "\r\n";
    if (obs.subsequentLines.size() == 4u) {
        for (const auto& line : obs.subsequentLines) {
            detail::validateNoLineBreakOrNull(line, "trophy subsequent line contains illegal character");
            const auto pos = out.tellp();
            require(pos >= 0 && static_cast<std::size_t>(pos) <= kMaxSaveInputBytes &&
                        line.size() + 2u <= kMaxSaveInputBytes - static_cast<std::size_t>(pos),
                    "serialized trophy document exceeds 1 MiB limit");
            out << line << "\r\n";
        }
    } else {
        out << "0\r\n\r\n0\r\n\r\n";
    }
    std::string result = out.str();
    require(result.size() <= kMaxSaveInputBytes,
            "serialized trophy document exceeds 1 MiB limit");
    return result;
}

// ---------------------------------------------------------------------------
// Sandboxed Config & Profile Store
// Manages config.cfg, profiles/<hunter>/{DinoPrefs.txt, trophies.txt, ep*.dat}
// strictly inside the caller-supplied SandboxRoot.
// ---------------------------------------------------------------------------

struct GameConfig {
    // Known cvars verified in _local_disasm/strings_gameplay.txt:
    //   last_hunter      VA 0x005F4EA0
    //   last_mission     VA 0x005F8950 / 0x005F8BC4 / 0x005F91CC
    //   game_autoreload  VA 0x005EEBE8
    //   cl_hud           VA 0x005EECFC
    //   cl_ammostring    VA 0x005EED28
    //   cl_huddepth      VA 0x005EED4C
    //   cl_showwind      VA 0x005EEE04
    //   cl_scopeindex    VA 0x005EEE38
    //   cl_fov           VA 0x005EEE5C
    //   interfacemusic   VA 0x005F0508 / 0x005F5FB0 / 0x005F60F8 / 0x005F9FA0
    //   quickexitmenu    VA 0x005F57C4 / 0x005F5F58
    //   snd_3denabled    VA 0x006023F8 (-- Sound settings 0x006024AD)
    //   snd_music        VA 0x00602470
    //   ambient_animals  VA 0x005F4EAC (also ambientanimals 0x005F04A4)
    //   gfx_fastscopes   VA 0x0060024C
    //   snd_3dresolution VA 0x00602408
    //   snd_3dsoftware   VA 0x0060241C
    //   inp_aiming_nload VA 0x006095B4
    //   inp_slope        VA 0x00609680
    //   cl_lgunimage     VA 0x005EEE24
    //   cfg_sysprofile   VA 0x0060005C
    //   game_projectiles VA 0x005EEBC0
    SaveScript script;

    std::string lastHunter() const {
        const auto val = getLastSetValue(script, "last_hunter");
        return val.has_value() ? std::string(detail::trimAscii(*val)) : std::string{};
    }
    void setLastHunter(std::string_view hunter) {
        upsertSetRecord(script, "last_hunter", detail::trimAscii(hunter), true);
    }
    std::string lastMission() const {
        const auto val = getLastSetValue(script, "last_mission");
        return val.has_value() ? std::string(detail::trimAscii(*val)) : std::string{};
    }
    void setLastMission(std::string_view mission) {
        upsertSetRecord(script, "last_mission", detail::trimAscii(mission), true);
    }
    std::optional<std::int32_t> hudEnabled() const {
        return getLastSetInt(script, "cl_hud");
    }
    void setHudEnabled(bool enabled) {
        upsertSetInt(script, "cl_hud", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> ammoStringEnabled() const {
        return getLastSetInt(script, "cl_ammostring");
    }
    void setAmmoStringEnabled(bool enabled) {
        upsertSetInt(script, "cl_ammostring", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> hudDepth() const {
        return getLastSetInt(script, "cl_huddepth");
    }
    void setHudDepth(std::int32_t depth) {
        upsertSetInt(script, "cl_huddepth", depth, false);
    }
    std::optional<std::int32_t> showWindEnabled() const {
        return getLastSetInt(script, "cl_showwind");
    }
    void setShowWindEnabled(bool enabled) {
        upsertSetInt(script, "cl_showwind", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> scopeIndex() const {
        return getLastSetInt(script, "cl_scopeindex");
    }
    void setScopeIndex(std::int32_t index) {
        upsertSetInt(script, "cl_scopeindex", index, false);
    }
    std::optional<std::int32_t> fov() const {
        return getLastSetInt(script, "cl_fov");
    }
    void setFov(std::int32_t degrees) {
        upsertSetInt(script, "cl_fov", degrees, false);
    }
    std::optional<std::int32_t> autoReloadEnabled() const {
        return getLastSetInt(script, "game_autoreload");
    }
    void setAutoReloadEnabled(bool enabled) {
        upsertSetInt(script, "game_autoreload", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> interfaceMusicEnabled() const {
        return getLastSetInt(script, "interfacemusic");
    }
    void setInterfaceMusicEnabled(bool enabled) {
        upsertSetInt(script, "interfacemusic", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> quickExitMenuEnabled() const {
        return getLastSetInt(script, "quickexitmenu");
    }
    void setQuickExitMenuEnabled(bool enabled) {
        upsertSetInt(script, "quickexitmenu", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> sound3DEnabled() const {
        return getLastSetInt(script, "snd_3denabled");
    }
    void setSound3DEnabled(bool enabled) {
        upsertSetInt(script, "snd_3denabled", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> soundMusicEnabled() const {
        return getLastSetInt(script, "snd_music");
    }
    void setSoundMusicEnabled(bool enabled) {
        upsertSetInt(script, "snd_music", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> ambientAnimalsEnabled() const {
        return getLastSetInt(script, "ambient_animals");
    }
    void setAmbientAnimalsEnabled(bool enabled) {
        upsertSetInt(script, "ambient_animals", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> fastScopesEnabled() const {
        return getLastSetInt(script, "gfx_fastscopes");
    }
    void setFastScopesEnabled(bool enabled) {
        upsertSetInt(script, "gfx_fastscopes", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> sound3DResolution() const {
        return getLastSetInt(script, "snd_3dresolution");
    }
    void setSound3DResolution(std::int32_t resolution) {
        upsertSetInt(script, "snd_3dresolution", resolution, false);
    }
    std::optional<std::int32_t> sound3DSoftware() const {
        return getLastSetInt(script, "snd_3dsoftware");
    }
    void setSound3DSoftware(bool enabled) {
        upsertSetInt(script, "snd_3dsoftware", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> inputAimingNoLoad() const {
        return getLastSetInt(script, "inp_aiming_nload");
    }
    void setInputAimingNoLoad(bool enabled) {
        upsertSetInt(script, "inp_aiming_nload", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> inputSlopeEnabled() const {
        return getLastSetInt(script, "inp_slope");
    }
    void setInputSlopeEnabled(bool enabled) {
        upsertSetInt(script, "inp_slope", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> leftGunImage() const {
        return getLastSetInt(script, "cl_lgunimage");
    }
    void setLeftGunImage(bool enabled) {
        upsertSetInt(script, "cl_lgunimage", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> systemProfile() const {
        return getLastSetInt(script, "cfg_sysprofile");
    }
    void setSystemProfile(std::int32_t profile) {
        upsertSetInt(script, "cfg_sysprofile", profile, false);
    }
    std::optional<std::int32_t> gameProjectilesEnabled() const {
        return getLastSetInt(script, "game_projectiles");
    }
    void setGameProjectilesEnabled(bool enabled) {
        upsertSetInt(script, "game_projectiles", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> resolutionWidth() const {
        return getLastSetInt(script, "res_width");
    }
    void setResolutionWidth(std::int32_t width) {
        upsertSetInt(script, "res_width", width, false);
    }
    std::optional<std::int32_t> resolutionHeight() const {
        return getLastSetInt(script, "res_height");
    }
    void setResolutionHeight(std::int32_t height) {
        upsertSetInt(script, "res_height", height, false);
    }
    std::optional<std::int32_t> borderlessFullscreen() const {
        return getLastSetInt(script, "vid_borderless");
    }
    void setBorderlessFullscreen(bool enabled) {
        upsertSetInt(script, "vid_borderless", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> vsyncEnabled() const {
        return getLastSetInt(script, "vid_vsync");
    }
    void setVsyncEnabled(bool enabled) {
        upsertSetInt(script, "vid_vsync", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> fpsCap() const {
        return getLastSetInt(script, "vid_fpscap");
    }
    void setFpsCap(std::int32_t cap) {
        upsertSetInt(script, "vid_fpscap", cap, false);
    }
    std::optional<std::int32_t> masterVolume() const {
        return getLastSetInt(script, "snd_volume");
    }
    void setMasterVolume(std::int32_t volumePercent) {
        upsertSetInt(script, "snd_volume", volumePercent, false);
    }
    std::optional<std::int32_t> mouseSensitivity() const {
        return getLastSetInt(script, "inp_sensitivity");
    }
    void setMouseSensitivity(std::int32_t sensitivityPercent) {
        upsertSetInt(script, "inp_sensitivity", sensitivityPercent, false);
    }
    std::optional<std::int32_t> invertMouseY() const {
        return getLastSetInt(script, "inp_inverty");
    }
    void setInvertMouseY(bool invert) {
        upsertSetInt(script, "inp_inverty", invert ? 1 : 0, false);
    }
    std::optional<std::int32_t> fogMode() const {
        return getLastSetInt(script, "gfx_fogmode");
    }
    void setFogMode(std::int32_t mode) {
        upsertSetInt(script, "gfx_fogmode", mode, false);
    }
    std::optional<std::int32_t> menuCrtFilter() const {
        return getLastSetInt(script, "gfx_menucrt");
    }
    void setMenuCrtFilter(bool enabled) {
        upsertSetInt(script, "gfx_menucrt", enabled ? 1 : 0, false);
    }
    std::optional<std::int32_t> msaaSamples() const { return getLastSetInt(script, "gfx_msaa"); }
    void setMsaaSamples(std::int32_t v) { upsertSetInt(script, "gfx_msaa", v, false); }
    std::optional<std::int32_t> anisoLevel() const { return getLastSetInt(script, "gfx_aniso"); }
    void setAnisoLevel(std::int32_t v) { upsertSetInt(script, "gfx_aniso", v, false); }
    std::optional<std::int32_t> drawDistance() const { return getLastSetInt(script, "gfx_drawdistance"); }
    void setDrawDistance(std::int32_t v) { upsertSetInt(script, "gfx_drawdistance", v, false); }
    std::optional<std::int32_t> shadowMode() const { return getLastSetInt(script, "gfx_shadows"); }
    void setShadowMode(std::int32_t v) { upsertSetInt(script, "gfx_shadows", v, false); }
    std::optional<std::int32_t> reflectionsEnabled() const { return getLastSetInt(script, "gfx_reflections"); }
    void setReflectionsEnabled(bool v) { upsertSetInt(script, "gfx_reflections", v ? 1 : 0, false); }
    std::vector<SetRecord> settings() const {
        return listSetRecords(script);
    }
    std::size_t settingCount() const {
        return countSetRecords(script);
    }
    bool hasSettingKey(std::string_view key) const {
        return hasSetKey(script, key);
    }
    bool removeSetting(std::string_view key) {
        return removeSetRecord(script, key);
    }
    std::size_t clearSettings() {
        return removeAllSetRecords(script);
    }
    bool copySetting(std::string_view srcKey, std::string_view dstKey) {
        return copySetRecord(script, srcKey, dstKey);
    }
    std::vector<std::string> settingKeysWithPrefix(std::string_view prefix) const {
        return findSetKeysWithPrefix(script, prefix);
    }
    std::size_t countSettingsWithPrefix(std::string_view prefix) const {
        return countSetKeysWithPrefix(script, prefix);
    }
    std::size_t removeSettingsWithPrefix(std::string_view prefix) {
        return removeSetKeysWithPrefix(script, prefix);
    }
    bool renameSetting(std::string_view oldKey, std::string_view newKey) {
        return renameSetRecord(script, oldKey, newKey);
    }
    bool swapSettings(std::string_view keyA, std::string_view keyB) {
        return swapSetRecords(script, keyA, keyB);
    }
    bool toggleSettingBool(std::string_view key) {
        return toggleSetBool(script, key);
    }
    std::size_t replaceSettingValue(std::string_view oldValue, std::string_view newValue) {
        return replaceSetValue(script, oldValue, newValue);
    }
    std::vector<SetDiffEntry> diffSettings(const GameConfig& other) const {
        return diffSetRecords(script, other.script);
    }
    std::size_t mergeSettings(const GameConfig& source, bool overwriteExisting = true) {
        return mergeSetRecords(script, source.script, overwriteExisting);
    }
    std::vector<BindRecord> binds() const {
        return listBindRecords(script);
    }
    std::optional<BindRecord> bindForKey(std::string_view key) const {
        return getLastBindRecord(script, key);
    }
    void setBind(std::string_view key,
                 std::string_view primaryCommand,
                 std::string_view secondaryCommand = {}) {
        upsertBindRecord(script, key, primaryCommand, secondaryCommand, true);
    }
    bool removeBind(std::string_view key) {
        return removeBindRecord(script, key);
    }
    std::size_t clearBinds() {
        return removeAllBindRecords(script);
    }
    std::size_t unbindCommand(std::string_view command) {
        return removeBindsForCommand(script, command);
    }
    std::vector<std::string> keysForCommand(std::string_view command) const {
        return findBindKeysForCommand(script, command);
    }
    bool isCommandBound(std::string_view command) const {
        return pp::profile::isCommandBound(script, command);
    }
    std::size_t bindCountForCommand(std::string_view command) const {
        return pp::profile::countBindsForCommand(script, command);
    }
    std::vector<std::string> bindCommands() const {
        return pp::profile::listBindCommands(script);
    }
    bool clearSecondaryBind(std::string_view key) {
        return pp::profile::clearSecondaryBind(script, key);
    }
    bool hasSecondaryBind(std::string_view key) const {
        return pp::profile::hasSecondaryBind(script, key);
    }
    bool setSecondaryBind(std::string_view key, std::string_view secondaryCommand) {
        return pp::profile::setSecondaryBind(script, key, secondaryCommand);
    }
    bool promoteSecondaryBind(std::string_view key) {
        return pp::profile::promoteSecondaryBind(script, key);
    }
    std::size_t replaceBindCommand(std::string_view oldCommand, std::string_view newCommand) {
        return pp::profile::replaceBindCommand(script, oldCommand, newCommand);
    }
    std::size_t bindCount() const {
        return countBindRecords(script);
    }
    bool hasBindKey(std::string_view key) const {
        return pp::profile::hasBindKey(script, key);
    }
    bool copyBindKey(std::string_view srcKey, std::string_view dstKey) {
        return pp::profile::copyBindKey(script, srcKey, dstKey);
    }
    bool remapBindKey(std::string_view oldKey, std::string_view newKey) {
        return pp::profile::remapBindKey(script, oldKey, newKey);
    }
    bool swapBindKeys(std::string_view keyA, std::string_view keyB) {
        return pp::profile::swapBindKeys(script, keyA, keyB);
    }
    std::vector<BindDiffEntry> diffBinds(const GameConfig& other) const {
        return diffBindRecords(script, other.script);
    }
    std::size_t mergeBinds(const GameConfig& source, bool overwriteExisting = true) {
        return mergeBindRecords(script, source.script, overwriteExisting);
    }
    std::vector<LayoutRecord> layouts() const {
        return listLayoutRecords(script);
    }
    std::optional<LayoutRecord> layoutForTarget(std::string_view target) const {
        return getLastLayoutRecord(script, target);
    }
    std::size_t layoutCount() const {
        return countLayoutRecords(script);
    }
    bool hasLayoutTarget(std::string_view target) const {
        return pp::profile::hasLayoutTarget(script, target);
    }
    std::vector<std::string> targetsForLayoutMode(std::string_view mode) const {
        return findLayoutTargetsForMode(script, mode);
    }
    std::vector<std::string> targetsForLayoutScreenRef(std::string_view screenRef) const {
        return findLayoutTargetsForScreenRef(script, screenRef);
    }
    std::vector<std::string> layoutModes() const {
        return findLayoutModes(script);
    }
    std::vector<std::string> layoutScreenRefs() const {
        return findLayoutScreenRefs(script);
    }
    void setLayout(std::string_view mode,
                   std::string_view target,
                   std::string_view screenRef,
                   bool quoted = false) {
        upsertLayoutRecord(script, mode, target, screenRef, quoted);
    }
    bool setLayoutMode(std::string_view target, std::string_view newMode) {
        return pp::profile::setLayoutMode(script, target, newMode);
    }
    bool setLayoutScreenRef(std::string_view target,
                            std::string_view newScreenRef,
                            bool quoted = false) {
        return pp::profile::setLayoutScreenRef(script, target, newScreenRef, quoted);
    }
    bool copyLayout(std::string_view sourceTarget, std::string_view destTarget) {
        return copyLayoutRecord(script, sourceTarget, destTarget);
    }
    bool remapLayoutTarget(std::string_view oldTarget, std::string_view newTarget) {
        return pp::profile::remapLayoutTarget(script, oldTarget, newTarget);
    }
    bool swapLayoutTargets(std::string_view targetA, std::string_view targetB) {
        return pp::profile::swapLayoutTargets(script, targetA, targetB);
    }
    bool isScreenRefUsed(std::string_view screenRef) const {
        return pp::profile::isScreenRefUsed(script, screenRef);
    }
    std::size_t countLayoutsForScreenRef(std::string_view screenRef) const {
        return pp::profile::countLayoutsForScreenRef(script, screenRef);
    }
    std::size_t countLayoutsForMode(std::string_view mode) const {
        return pp::profile::countLayoutsForMode(script, mode);
    }
    std::size_t replaceLayoutScreenRef(std::string_view oldScreenRef,
                                       std::string_view newScreenRef,
                                       bool quoted = false) {
        return pp::profile::replaceLayoutScreenRef(script, oldScreenRef, newScreenRef, quoted);
    }
    std::size_t replaceLayoutMode(std::string_view oldMode,
                                  std::string_view newMode) {
        return pp::profile::replaceLayoutMode(script, oldMode, newMode);
    }
    bool toggleLayoutMode(std::string_view target) {
        return pp::profile::toggleLayoutMode(script, target);
    }
    bool removeLayout(std::string_view target) {
        return removeLayoutRecord(script, target);
    }
    std::size_t removeLayoutsForMode(std::string_view mode) {
        return pp::profile::removeLayoutsForMode(script, mode);
    }
    std::size_t removeLayoutsForScreenRef(std::string_view screenRef) {
        return pp::profile::removeLayoutsForScreenRef(script, screenRef);
    }
    std::size_t clearLayouts() {
        return removeAllLayoutRecords(script);
    }
    std::vector<LayoutDiffEntry> diffLayouts(const GameConfig& other) const {
        return diffLayoutRecords(script, other.script);
    }
    std::size_t mergeLayouts(const GameConfig& source, bool overwriteExisting = true) {
        return mergeLayoutRecords(script, source.script, overwriteExisting);
    }

    struct ConfigDiff {
        std::vector<SetDiffEntry> settings;
        std::vector<BindDiffEntry> binds;
        std::vector<LayoutDiffEntry> layouts;

        bool empty() const noexcept {
            return settings.empty() && binds.empty() && layouts.empty();
        }
        std::size_t totalCount() const noexcept {
            return settings.size() + binds.size() + layouts.size();
        }
    };

    struct ConfigMergeStats {
        std::size_t settingsMerged = 0;
        std::size_t bindsMerged = 0;
        std::size_t layoutsMerged = 0;

        std::size_t total() const noexcept {
            return settingsMerged + bindsMerged + layoutsMerged;
        }
    };

    // Computes sorted last-wins differences across `set`, `bind`, and `layout` records.
    ConfigDiff diff(const GameConfig& other) const {
        ConfigDiff result;
        result.settings = diffSettings(other);
        result.binds = diffBinds(other);
        result.layouts = diffLayouts(other);
        return result;
    }

    // Merges active (last-wins) `set`, `bind`, and `layout` records from <source>
    // into this config while preserving comments and unrelated entries.
    ConfigMergeStats merge(const GameConfig& source, bool overwriteExisting = true) {
        ConfigMergeStats stats;
        stats.settingsMerged = mergeSettings(source, overwriteExisting);
        stats.bindsMerged = mergeBinds(source, overwriteExisting);
        stats.layoutsMerged = mergeLayouts(source, overwriteExisting);
        return stats;
    }

    struct ConfigSummary {
        std::size_t setEntryCount = 0;
        std::size_t bindEntryCount = 0;
        std::size_t layoutEntryCount = 0;
        std::size_t commentCount = 0;
        std::size_t blankCount = 0;
        std::size_t unknownCount = 0;
        std::size_t activeSettingCount = 0;
        std::size_t activeBindCount = 0;
        std::size_t activeLayoutCount = 0;

        std::size_t totalEntries() const noexcept {
            return setEntryCount + bindEntryCount + layoutEntryCount +
                   commentCount + blankCount + unknownCount;
        }
    };

    // Summarizes raw script entry counts and active (last-wins) record counts.
    ConfigSummary summary() const {
        ConfigSummary s;
        for (const auto& entry : script.entries) {
            switch (entry.kind) {
                case ScriptKind::set:
                    ++s.setEntryCount;
                    break;
                case ScriptKind::bind:
                    ++s.bindEntryCount;
                    break;
                case ScriptKind::layout:
                    ++s.layoutEntryCount;
                    break;
                case ScriptKind::comment:
                    ++s.commentCount;
                    break;
                case ScriptKind::blank:
                    ++s.blankCount;
                    break;
                case ScriptKind::unknown:
                    ++s.unknownCount;
                    break;
            }
        }
        s.activeSettingCount = settingCount();
        s.activeBindCount = bindCount();
        s.activeLayoutCount = layoutCount();
        return s;
    }
};

class SandboxProfileStore {
public:
    explicit SandboxProfileStore(SandboxRoot root) : root_(std::move(root)) {
        require(root_.valid(), "SandboxProfileStore requires a valid SandboxRoot");
    }

    const SandboxRoot& root() const noexcept { return root_; }

    GameConfig loadConfig() const {
        GameConfig cfg;
        if (auto text = root_.readTextFileIfExists(root_.resolveChild(kConfigFileName))) {
            cfg.script = parseSaveScript(*text);
        }
        return cfg;
    }

    void saveConfig(const GameConfig& cfg) const {
        root_.writeTextFileAtomic(root_.resolveChild(kConfigFileName), serializeSaveScript(cfg.script));
    }

    static std::string configBackupFileName(std::string_view snapshotName) {
        SandboxRoot::validateComponent(snapshotName);
        std::string fileName(snapshotName);
        fileName.append(".cfg");
        SandboxRoot::validateComponent(fileName);
        return fileName;
    }

    // Saves a validated snapshot of the current sandbox config.cfg to
    // config_backups/<snapshotName>.cfg. Returns false if config.cfg does not exist.
    bool backupConfig(std::string_view snapshotName) const {
        const std::string fileName = configBackupFileName(snapshotName);
        auto text = root_.readTextFileIfExists(root_.resolveChild(kConfigFileName));
        if (!text) {
            return false;
        }
        const SaveScript parsed = parseSaveScript(*text);
        const std::string serialized = serializeSaveScript(parsed);
        const auto backupsDir = root_.resolveChild(kConfigBackupsDirName);
        const auto target = root_.resolveNested({kConfigBackupsDirName, fileName});
        // Reject directory targets before creating config_backups/.
        std::error_code ec;
        if (std::filesystem::is_directory(target, ec) && !ec) {
            throw std::runtime_error("config backup target is a directory: " + fileName);
        }
        root_.ensureDirectoryExists(backupsDir);
        root_.writeTextFileAtomic(target, serialized);
        return true;
    }

    std::optional<GameConfig> loadConfigBackup(std::string_view snapshotName) const {
        const std::string fileName = configBackupFileName(snapshotName);
        auto text = root_.readTextFileIfExists(root_.resolveNested({kConfigBackupsDirName, fileName}));
        if (!text) {
            return std::nullopt;
        }
        GameConfig cfg;
        cfg.script = parseSaveScript(*text);
        return cfg;
    }

    // Restores config_backups/<snapshotName>.cfg into config.cfg after validating
    // its syntax. Returns false if the backup does not exist.
    bool restoreConfig(std::string_view snapshotName) const {
        const std::string fileName = configBackupFileName(snapshotName);
        auto text = root_.readTextFileIfExists(root_.resolveNested({kConfigBackupsDirName, fileName}));
        if (!text) {
            return false;
        }
        const SaveScript parsed = parseSaveScript(*text);
        const std::string serialized = serializeSaveScript(parsed);
        root_.writeTextFileAtomic(root_.resolveChild(kConfigFileName), serialized);
        return true;
    }

    std::vector<std::string> listConfigBackups() const {
        const auto backupsDir = root_.resolveChild(kConfigBackupsDirName);
        std::vector<std::string> names;
        std::error_code ec;
        if (!std::filesystem::is_directory(backupsDir, ec) || ec) {
            return names;
        }
        for (const auto& entry : std::filesystem::directory_iterator(backupsDir, ec)) {
            if (ec) break;
            std::error_code entryEc;
            if (!entry.is_regular_file(entryEc) || entryEc) {
                continue;
            }
            const std::string fileName = entry.path().filename().string();
            if (fileName.size() > 4u && fileName.compare(fileName.size() - 4u, 4u, ".cfg") == 0) {
                names.push_back(fileName.substr(0u, fileName.size() - 4u));
            }
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    bool deleteConfigBackup(std::string_view snapshotName) const {
        const std::string fileName = configBackupFileName(snapshotName);
        return root_.removeFileIfExists(root_.resolveNested({kConfigBackupsDirName, fileName}));
    }

    bool configBackupExists(std::string_view snapshotName) const {
        const std::string fileName = configBackupFileName(snapshotName);
        const auto target = root_.resolveNested({kConfigBackupsDirName, fileName});
        std::error_code ec;
        return std::filesystem::is_regular_file(target, ec) && !ec;
    }

    // Copies config_backups/<sourceName>.cfg to config_backups/<destName>.cfg after
    // validating both names and the source script syntax. Returns false if source
    // does not exist.
    bool copyConfigBackup(std::string_view sourceName, std::string_view destName) const {
        const std::string srcFile = configBackupFileName(sourceName);
        const std::string dstFile = configBackupFileName(destName);
        auto text = root_.readTextFileIfExists(root_.resolveNested({kConfigBackupsDirName, srcFile}));
        if (!text) {
            return false;
        }
        const SaveScript parsed = parseSaveScript(*text);
        const std::string serialized = serializeSaveScript(parsed);
        const auto target = root_.resolveNested({kConfigBackupsDirName, dstFile});
        std::error_code ec;
        if (std::filesystem::is_directory(target, ec) && !ec) {
            throw std::runtime_error("config backup target is a directory: " + dstFile);
        }
        root_.writeTextFileAtomic(target, serialized);
        return true;
    }

    // Renames config_backups/<oldName>.cfg to config_backups/<newName>.cfg after
    // validating both names and the source script syntax. Returns false if source
    // does not exist. If oldName == newName and exists, returns true after validating.
    bool renameConfigBackup(std::string_view oldName, std::string_view newName) const {
        const std::string oldFile = configBackupFileName(oldName);
        const std::string newFile = configBackupFileName(newName);
        auto text = root_.readTextFileIfExists(root_.resolveNested({kConfigBackupsDirName, oldFile}));
        if (!text) {
            return false;
        }
        const SaveScript parsed = parseSaveScript(*text);
        const std::string serialized = serializeSaveScript(parsed);
        if (oldFile == newFile) {
            return true;
        }
        const auto oldPath = root_.resolveNested({kConfigBackupsDirName, oldFile});
        const auto target = root_.resolveNested({kConfigBackupsDirName, newFile});
        std::error_code ec;
        if (std::filesystem::is_directory(target, ec) && !ec) {
            throw std::runtime_error("config backup target is a directory: " + newFile);
        }
        if (detail::sameExistingPath(oldPath, target)) {
            // Case-only rename on a case-insensitive filesystem: rename in place
            // without deleting the source path (which refers to the same file).
            std::filesystem::rename(oldPath, target, ec);
            if (ec) {
                throw std::runtime_error("failed to rename config backup '" +
                                         std::string(oldName) + "' to '" +
                                         std::string(newName) + "': " + ec.message());
            }
            return true;
        }
        root_.writeTextFileAtomic(target, serialized);
        root_.removeFileIfExists(oldPath);
        return true;
    }

    // Removes all regular *.cfg backup files inside config_backups/ while leaving
    // subdirectories and non-.cfg files untouched. Returns the number deleted.
    std::size_t clearConfigBackups() const {
        const auto names = listConfigBackups();
        std::size_t removed = 0;
        for (const auto& name : names) {
            if (deleteConfigBackup(name)) {
                ++removed;
            }
        }
        return removed;
    }

    std::vector<std::string> listProfiles() const {
        const auto profilesDir = root_.resolveChild("profiles");
        std::vector<std::string> names;
        std::error_code ec;
        if (!std::filesystem::is_directory(profilesDir, ec) || ec) {
            return names;
        }
        for (const auto& entry : std::filesystem::directory_iterator(profilesDir, ec)) {
            if (ec) break;
            std::error_code entryEc;
            if (entry.is_directory(entryEc) && !entryEc) {
                names.push_back(entry.path().filename().string());
            }
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    bool profileExists(std::string_view hunterName) const {
        SandboxRoot::validateComponent(hunterName);
        const auto dir = root_.resolveNested({"profiles", hunterName});
        std::error_code ec;
        return std::filesystem::is_directory(dir, ec) && !ec;
    }

    // Lists sorted valid episode marker basenames (ep11.dat..ep43.dat) present
    // inside profiles/<hunterName>/.
    std::vector<std::string> listProfileEpisodeMarkers(std::string_view hunterName) const {
        SandboxRoot::validateComponent(hunterName);
        const auto dir = root_.resolveNested({"profiles", hunterName});
        std::vector<std::string> markers;
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec) || ec) {
            return markers;
        }
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            if (ec) break;
            std::error_code entryEc;
            if (!entry.is_regular_file(entryEc) || entryEc) {
                continue;
            }
            const std::string fileName = entry.path().filename().string();
            if (fileName.size() == 8u &&
                fileName[0] == 'e' && fileName[1] == 'p' &&
                fileName[2] >= '1' && fileName[2] <= '4' &&
                fileName[3] >= '1' && fileName[3] <= '3' &&
                fileName.compare(4u, 4u, ".dat") == 0) {
                markers.push_back(fileName);
            }
        }
        std::sort(markers.begin(), markers.end());
        return markers;
    }

    // Validates and copies a profile directory's DinoPrefs.txt, trophies.txt, and
    // ep*.dat markers to a new hunter profile name inside the sandbox. Returns
    // false if sourceName does not exist. Throws if destName already exists (when
    // destName != sourceName) or if any known source save file is corrupt.
    bool copyProfile(std::string_view sourceName, std::string_view destName) const {
        SandboxRoot::validateComponent(sourceName);
        SandboxRoot::validateComponent(destName);
        const auto srcDir = root_.resolveNested({"profiles", sourceName});
        std::error_code ec;
        if (!std::filesystem::is_directory(srcDir, ec) || ec) {
            return false;
        }
        const auto dstDir = root_.resolveNested({"profiles", destName});
        const bool sameDir = sourceName == destName || detail::sameExistingPath(srcDir, dstDir);
        if (!sameDir && profileExists(destName)) {
            throw std::runtime_error("destination profile already exists: " + std::string(destName));
        }

        // Pre-read and validate all known save artifacts before creating destDir.
        std::optional<std::string> prefsSerialized;
        if (auto prefsText = root_.readTextFileIfExists(
                root_.resolveNested({"profiles", sourceName, kDinoPrefsFileName}))) {
            SaveScript prefs = parseSaveScript(*prefsText);
            if (!sameDir && getLastSetValue(prefs, "hunter_name").has_value()) {
                upsertSetRecord(prefs, "hunter_name", destName, true);
            }
            prefsSerialized = serializeSaveScript(prefs);
        }
        std::optional<std::string> trophiesSerialized;
        if (auto trophiesText = root_.readTextFileIfExists(
                root_.resolveNested({"profiles", sourceName, kTrophiesFileName}))) {
            const TrophyDocument doc = parseTrophies(*trophiesText);
            (void)doc;
            trophiesSerialized = *trophiesText;
        }
        std::vector<std::pair<std::string, std::string>> markerPayloads;
        for (const auto& base : listProfileEpisodeMarkers(sourceName)) {
            auto markerText = root_.readTextFileIfExists(
                root_.resolveNested({"profiles", sourceName, base}));
            if (!markerText) continue;
            const EpisodeMarker parsed = parseEpisodeMarker(base, *markerText);
            markerPayloads.emplace_back(base, serializeEpisodeMarker(parsed));
        }

        if (sameDir) {
            return true;
        }

        const auto dstPrefsPath = root_.resolveNested({"profiles", destName, kDinoPrefsFileName});
        const auto dstTrophiesPath = root_.resolveNested({"profiles", destName, kTrophiesFileName});
        auto requireNotDir = [](const std::filesystem::path& target) {
            std::error_code dirEc;
            if (std::filesystem::is_directory(target, dirEc) && !dirEc) {
                throw std::runtime_error("profile target is a directory: " +
                                         target.filename().string());
            }
        };
        if (prefsSerialized) requireNotDir(dstPrefsPath);
        if (trophiesSerialized) requireNotDir(dstTrophiesPath);
        for (const auto& [base, _] : markerPayloads) {
            requireNotDir(root_.resolveNested({"profiles", destName, base}));
        }

        root_.ensureDirectoryExists(dstDir);
        if (prefsSerialized) {
            root_.writeTextFileAtomic(dstPrefsPath, *prefsSerialized);
        }
        if (trophiesSerialized) {
            root_.writeTextFileAtomic(dstTrophiesPath, *trophiesSerialized);
        }
        for (const auto& [base, payload] : markerPayloads) {
            root_.writeTextFileAtomic(root_.resolveNested({"profiles", destName, base}), payload);
        }
        return true;
    }

    // Validates and renames a hunter profile directory inside the sandbox.
    // Returns false if oldName does not exist. Throws if newName already exists
    // (when newName != oldName) or if any known source save file is corrupt.
    bool renameProfile(std::string_view oldName, std::string_view newName) const {
        SandboxRoot::validateComponent(oldName);
        SandboxRoot::validateComponent(newName);
        const auto oldDir = root_.resolveNested({"profiles", oldName});
        std::error_code ec;
        if (!std::filesystem::is_directory(oldDir, ec) || ec) {
            return false;
        }
        const auto newDir = root_.resolveNested({"profiles", newName});
        const bool sameDir = oldName == newName || detail::sameExistingPath(oldDir, newDir);
        if (!sameDir && profileExists(newName)) {
            throw std::runtime_error("destination profile already exists: " + std::string(newName));
        }

        // Pre-validate known save artifacts before renaming.
        std::optional<std::string> updatedPrefsSerialized;
        if (auto prefsText = root_.readTextFileIfExists(
                root_.resolveNested({"profiles", oldName, kDinoPrefsFileName}))) {
            SaveScript prefs = parseSaveScript(*prefsText);
            if (oldName != newName && getLastSetValue(prefs, "hunter_name").has_value()) {
                upsertSetRecord(prefs, "hunter_name", newName, true);
                updatedPrefsSerialized = serializeSaveScript(prefs);
            }
        }
        if (auto trophiesText = root_.readTextFileIfExists(
                root_.resolveNested({"profiles", oldName, kTrophiesFileName}))) {
            (void)parseTrophies(*trophiesText);
        }
        for (const auto& base : listProfileEpisodeMarkers(oldName)) {
            auto markerText = root_.readTextFileIfExists(
                root_.resolveNested({"profiles", oldName, base}));
            if (markerText) {
                (void)parseEpisodeMarker(base, *markerText);
            }
        }

        if (oldName == newName) {
            return true;
        }

        std::filesystem::rename(oldDir, newDir, ec);
        if (ec) {
            throw std::runtime_error("failed to rename profile '" + std::string(oldName) +
                                     "' to '" + std::string(newName) + "': " + ec.message());
        }
        if (updatedPrefsSerialized) {
            root_.writeTextFileAtomic(
                root_.resolveNested({"profiles", newName, kDinoPrefsFileName}),
                *updatedPrefsSerialized);
        }
        return true;
    }

    void createProfile(std::string_view hunterName) const {
        SandboxRoot::validateComponent(hunterName);
        const auto dir = root_.resolveNested({"profiles", hunterName});
        root_.ensureDirectoryExists(dir);
    }

    bool deleteProfile(std::string_view hunterName) const {
        SandboxRoot::validateComponent(hunterName);
        const auto dir = root_.resolveNested({"profiles", hunterName});
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec) || ec) {
            return false;
        }
        const auto removed = std::filesystem::remove_all(dir, ec);
        return !ec && removed > 0;
    }

    std::optional<SaveScript> loadDinoPrefs(std::string_view hunterName) const {
        auto text = root_.readTextFileIfExists(root_.resolveNested({"profiles", hunterName, kDinoPrefsFileName}));
        if (!text) return std::nullopt;
        return parseSaveScript(*text);
    }

    void saveDinoPrefs(std::string_view hunterName, const SaveScript& prefs) const {
        root_.writeTextFileAtomic(root_.resolveNested({"profiles", hunterName, kDinoPrefsFileName}),
                                  serializeSaveScript(prefs));
    }

    std::optional<TrophyDocument> loadTrophies(std::string_view hunterName) const {
        auto text = root_.readTextFileIfExists(root_.resolveNested({"profiles", hunterName, kTrophiesFileName}));
        if (!text) return std::nullopt;
        return parseTrophies(*text);
    }

    void saveTrophies(std::string_view hunterName, const TrophyObserved& trophies) const {
        root_.writeTextFileAtomic(root_.resolveNested({"profiles", hunterName, kTrophiesFileName}),
                                  serializeTrophyObserved(trophies));
    }

    std::optional<EpisodeMarker> loadEpisodeMarker(std::string_view hunterName, int firstDigit, int secondDigit) const {
        return loadEpisodeMarkerInDir(root_.resolveNested({"profiles", hunterName}),
                                      firstDigit, secondDigit);
    }

    void saveEpisodeMarker(std::string_view hunterName, const EpisodeMarker& marker) const {
        const std::string base = episodeBasename(marker.firstDigit, marker.secondDigit);
        root_.writeTextFileAtomic(root_.resolveNested({"profiles", hunterName, base}),
                                  serializeEpisodeMarker(marker));
    }

    bool deleteProfileEpisodeMarker(std::string_view hunterName, int firstDigit, int secondDigit) const {
        SandboxRoot::validateComponent(hunterName);
        const std::string base = episodeBasename(firstDigit, secondDigit);
        return root_.removeFileIfExists(root_.resolveNested({"profiles", hunterName, base}));
    }

    std::size_t clearProfileEpisodeMarkers(std::string_view hunterName) const {
        SandboxRoot::validateComponent(hunterName);
        const auto markers = listProfileEpisodeMarkers(hunterName);
        std::size_t removed = 0;
        for (const auto& base : markers) {
            if (root_.removeFileIfExists(root_.resolveNested({"profiles", hunterName, base}))) {
                ++removed;
            }
        }
        return removed;
    }

    // --- Sandboxed profile backups (profile_backups/<snapshotName>/) ---

    bool profileBackupExists(std::string_view snapshotName) const {
        SandboxRoot::validateComponent(snapshotName);
        const auto dir = root_.resolveNested({kProfileBackupsDirName, snapshotName});
        std::error_code ec;
        return std::filesystem::is_directory(dir, ec) && !ec;
    }

    std::vector<std::string> listProfileBackups() const {
        const auto backupsDir = root_.resolveChild(kProfileBackupsDirName);
        std::vector<std::string> names;
        std::error_code ec;
        if (!std::filesystem::is_directory(backupsDir, ec) || ec) {
            return names;
        }
        for (const auto& entry : std::filesystem::directory_iterator(backupsDir, ec)) {
            if (ec) break;
            std::error_code entryEc;
            if (entry.is_directory(entryEc) && !entryEc) {
                names.push_back(entry.path().filename().string());
            }
        }
        std::sort(names.begin(), names.end());
        return names;
    }

    // Snapshots profiles/<hunterName>/ into profile_backups/<snapshotName>/
    // after pre-validating DinoPrefs.txt, trophies.txt, and ep*.dat markers.
    // Returns false if the source profile does not exist.
    bool backupProfile(std::string_view hunterName, std::string_view snapshotName) const {
        SandboxRoot::validateComponent(hunterName);
        SandboxRoot::validateComponent(snapshotName);
        const auto srcDir = root_.resolveNested({"profiles", hunterName});
        std::error_code ec;
        if (!std::filesystem::is_directory(srcDir, ec) || ec) {
            return false;
        }
        const auto dstDir = root_.resolveNested({kProfileBackupsDirName, snapshotName});
        validateAndCopyProfileArtifacts(srcDir, dstDir, /*hunterNameOverride=*/std::nullopt);
        return true;
    }

    // Restores profile_backups/<snapshotName>/ into profiles/<targetHunterName>/
    // after pre-validating all known save artifacts. When overwriteExisting is
    // false, throws if the target profile already exists. Returns false if the
    // backup snapshot does not exist.
    bool restoreProfileBackup(std::string_view snapshotName,
                              std::string_view targetHunterName,
                              bool overwriteExisting = true) const {
        SandboxRoot::validateComponent(snapshotName);
        SandboxRoot::validateComponent(targetHunterName);
        const auto srcDir = root_.resolveNested({kProfileBackupsDirName, snapshotName});
        std::error_code ec;
        if (!std::filesystem::is_directory(srcDir, ec) || ec) {
            return false;
        }
        if (!overwriteExisting && profileExists(targetHunterName)) {
            throw std::runtime_error("destination profile already exists: " +
                                     std::string(targetHunterName));
        }
        const auto dstDir = root_.resolveNested({"profiles", targetHunterName});
        validateAndCopyProfileArtifacts(srcDir, dstDir, targetHunterName);
        return true;
    }

    bool deleteProfileBackup(std::string_view snapshotName) const {
        SandboxRoot::validateComponent(snapshotName);
        const auto dir = root_.resolveNested({kProfileBackupsDirName, snapshotName});
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec) || ec) {
            return false;
        }
        const auto removed = std::filesystem::remove_all(dir, ec);
        return !ec && removed > 0;
    }

    // Copies profile_backups/<sourceName>/ to profile_backups/<destName>/
    // after pre-validating DinoPrefs.txt, trophies.txt, and ep*.dat markers.
    // Returns false if the source snapshot does not exist.
    bool copyProfileBackup(std::string_view sourceName, std::string_view destName) const {
        SandboxRoot::validateComponent(sourceName);
        SandboxRoot::validateComponent(destName);
        const auto srcDir = root_.resolveNested({kProfileBackupsDirName, sourceName});
        std::error_code ec;
        if (!std::filesystem::is_directory(srcDir, ec) || ec) {
            return false;
        }
        const auto dstDir = root_.resolveNested({kProfileBackupsDirName, destName});
        if (sourceName == destName || detail::sameExistingPath(srcDir, dstDir)) {
            // Still validate known artifacts when self-copying (including case-only on Windows).
            if (auto prefsText = root_.readTextFileIfExists(srcDir / kDinoPrefsFileName)) {
                (void)parseSaveScript(*prefsText);
            }
            if (auto trophiesText = root_.readTextFileIfExists(srcDir / kTrophiesFileName)) {
                (void)parseTrophies(*trophiesText);
            }
            for (const auto& base : listEpisodeMarkersInDir(srcDir)) {
                if (auto markerText = root_.readTextFileIfExists(srcDir / base)) {
                    (void)parseEpisodeMarker(base, *markerText);
                }
            }
            return true;
        }
        validateAndCopyProfileArtifacts(srcDir, dstDir, /*hunterNameOverride=*/std::nullopt);
        return true;
    }

    // Renames profile_backups/<oldName>/ to profile_backups/<newName>/ after
    // pre-validating all known save artifacts. Throws if a different destination
    // snapshot already exists. Returns false if the source snapshot does not exist.
    bool renameProfileBackup(std::string_view oldName, std::string_view newName) const {
        SandboxRoot::validateComponent(oldName);
        SandboxRoot::validateComponent(newName);
        const auto oldDir = root_.resolveNested({kProfileBackupsDirName, oldName});
        std::error_code ec;
        if (!std::filesystem::is_directory(oldDir, ec) || ec) {
            return false;
        }
        const auto newDir = root_.resolveNested({kProfileBackupsDirName, newName});
        const bool sameDir = oldName == newName || detail::sameExistingPath(oldDir, newDir);
        if (!sameDir && profileBackupExists(newName)) {
            throw std::runtime_error("destination profile backup already exists: " +
                                     std::string(newName));
        }

        if (auto prefsText = root_.readTextFileIfExists(oldDir / kDinoPrefsFileName)) {
            (void)parseSaveScript(*prefsText);
        }
        if (auto trophiesText = root_.readTextFileIfExists(oldDir / kTrophiesFileName)) {
            (void)parseTrophies(*trophiesText);
        }
        for (const auto& base : listEpisodeMarkersInDir(oldDir)) {
            if (auto markerText = root_.readTextFileIfExists(oldDir / base)) {
                (void)parseEpisodeMarker(base, *markerText);
            }
        }

        if (oldName == newName) {
            return true;
        }

        std::filesystem::rename(oldDir, newDir, ec);
        if (ec) {
            throw std::runtime_error("failed to rename profile backup '" + std::string(oldName) +
                                     "' to '" + std::string(newName) + "': " + ec.message());
        }
        return true;
    }

    std::optional<SaveScript> loadProfileBackupDinoPrefs(std::string_view snapshotName) const {
        SandboxRoot::validateComponent(snapshotName);
        auto text = root_.readTextFileIfExists(
            root_.resolveNested({kProfileBackupsDirName, snapshotName, kDinoPrefsFileName}));
        if (!text) return std::nullopt;
        return parseSaveScript(*text);
    }

    std::optional<TrophyDocument> loadProfileBackupTrophies(std::string_view snapshotName) const {
        SandboxRoot::validateComponent(snapshotName);
        auto text = root_.readTextFileIfExists(
            root_.resolveNested({kProfileBackupsDirName, snapshotName, kTrophiesFileName}));
        if (!text) return std::nullopt;
        return parseTrophies(*text);
    }

    std::vector<std::string> listProfileBackupEpisodeMarkers(std::string_view snapshotName) const {
        SandboxRoot::validateComponent(snapshotName);
        return listEpisodeMarkersInDir(root_.resolveNested({kProfileBackupsDirName, snapshotName}));
    }

    std::optional<EpisodeMarker> loadProfileBackupEpisodeMarker(std::string_view snapshotName,
                                                                int firstDigit,
                                                                int secondDigit) const {
        SandboxRoot::validateComponent(snapshotName);
        return loadEpisodeMarkerInDir(root_.resolveNested({kProfileBackupsDirName, snapshotName}),
                                      firstDigit, secondDigit);
    }

    std::size_t clearProfileBackups() const {
        const auto names = listProfileBackups();
        std::size_t removed = 0;
        for (const auto& name : names) {
            if (deleteProfileBackup(name)) {
                ++removed;
            }
        }
        return removed;
    }

private:
    std::optional<EpisodeMarker> loadEpisodeMarkerInDir(const std::filesystem::path& dir,
                                                        int firstDigit,
                                                        int secondDigit) const {
        const std::string base = episodeBasename(firstDigit, secondDigit);
        auto text = root_.readTextFileIfExists(dir / base);
        if (!text) return std::nullopt;
        return parseEpisodeMarker(base, *text);
    }

    static std::vector<std::string> listEpisodeMarkersInDir(const std::filesystem::path& dir) {
        std::vector<std::string> markers;
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec) || ec) {
            return markers;
        }
        for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
            if (ec) break;
            std::error_code entryEc;
            if (!entry.is_regular_file(entryEc) || entryEc) {
                continue;
            }
            const std::string fileName = entry.path().filename().string();
            if (fileName.size() == 8u &&
                fileName[0] == 'e' && fileName[1] == 'p' &&
                fileName[2] >= '1' && fileName[2] <= '4' &&
                fileName[3] >= '1' && fileName[3] <= '3' &&
                fileName.compare(4u, 4u, ".dat") == 0) {
                markers.push_back(fileName);
            }
        }
        std::sort(markers.begin(), markers.end());
        return markers;
    }

    void validateAndCopyProfileArtifacts(const std::filesystem::path& srcDir,
                                         const std::filesystem::path& dstDir,
                                         std::optional<std::string_view> hunterNameOverride) const {
        std::optional<std::string> prefsSerialized;
        if (auto prefsText = root_.readTextFileIfExists(srcDir / kDinoPrefsFileName)) {
            SaveScript prefs = parseSaveScript(*prefsText);
            if (hunterNameOverride.has_value() && getLastSetValue(prefs, "hunter_name").has_value()) {
                upsertSetRecord(prefs, "hunter_name", *hunterNameOverride, true);
            }
            prefsSerialized = serializeSaveScript(prefs);
        }

        std::optional<std::string> trophiesSerialized;
        if (auto trophiesText = root_.readTextFileIfExists(srcDir / kTrophiesFileName)) {
            const TrophyDocument doc = parseTrophies(*trophiesText);
            (void)doc;
            trophiesSerialized = *trophiesText;
        }

        std::vector<std::pair<std::string, std::string>> markerPayloads;
        for (const auto& base : listEpisodeMarkersInDir(srcDir)) {
            auto markerText = root_.readTextFileIfExists(srcDir / base);
            if (!markerText) continue;
            const EpisodeMarker parsed = parseEpisodeMarker(base, *markerText);
            markerPayloads.emplace_back(base, serializeEpisodeMarker(parsed));
        }

        auto requireNotDir = [](const std::filesystem::path& target) {
            std::error_code dirEc;
            if (std::filesystem::is_directory(target, dirEc) && !dirEc) {
                throw std::runtime_error("profile target is a directory: " +
                                         target.filename().string());
            }
        };
        const auto dstPrefsPath = dstDir / kDinoPrefsFileName;
        const auto dstTrophiesPath = dstDir / kTrophiesFileName;
        if (prefsSerialized) requireNotDir(dstPrefsPath);
        if (trophiesSerialized) requireNotDir(dstTrophiesPath);
        for (const auto& [base, _] : markerPayloads) {
            requireNotDir(dstDir / base);
        }

        // Remove stale episode markers when overwriting an existing destination.
        std::error_code dstEc;
        if (std::filesystem::is_directory(dstDir, dstEc) && !dstEc) {
            for (const auto& existingBase : listEpisodeMarkersInDir(dstDir)) {
                bool stillPresent = false;
                for (const auto& [base, _] : markerPayloads) {
                    if (base == existingBase) {
                        stillPresent = true;
                        break;
                    }
                }
                if (!stillPresent) {
                    root_.removeFileIfExists(dstDir / existingBase);
                }
            }
        }

        root_.ensureDirectoryExists(dstDir);
        if (prefsSerialized) {
            root_.writeTextFileAtomic(dstPrefsPath, *prefsSerialized);
        }
        if (trophiesSerialized) {
            root_.writeTextFileAtomic(dstTrophiesPath, *trophiesSerialized);
        }
        for (const auto& [base, payload] : markerPayloads) {
            root_.writeTextFileAtomic(dstDir / base, payload);
        }
    }

    SandboxRoot root_;
};

} // namespace pp::profile
