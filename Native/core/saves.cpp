#include "core/saves.hpp"
#include "assets.hpp"
#include <limits>
#include <utility>

namespace pp {
namespace {
bool isHspace(char c) { return c == ' ' || c == '\t'; }
bool isAsciiLetter(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }

void validateSaveBytes(std::string_view text) {
    require(text.size() <= kMaxSaveInputBytes, "save input exceeds 1 MiB");
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto b = static_cast<unsigned char>(text[i]);
        require(b != 0u, "save input contains embedded NUL");
        if (b == '\r') {
            require(i + 1 < text.size() && text[i + 1] == '\n', "save input contains bare CR");
            continue;
        }
        require((b >= 0x20u && b != 0x7Fu) || b == '\t' || b == '\n',
                "save input contains unsupported control byte");
    }
}

std::vector<std::string_view> splitPhysicalLines(std::string_view text) {
    std::vector<std::string_view> lines;
    std::size_t pos = 0;
    while (pos < text.size()) {
        const std::size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) {
            lines.push_back(text.substr(pos));
            break;
        }
        const std::size_t end = (nl > pos && text[nl - 1] == '\r') ? nl - 1 : nl;
        lines.push_back(text.substr(pos, end - pos));
        pos = nl + 1;
    }
    return lines;
}

std::optional<std::int32_t> parseSignedInt32(std::string_view s) {
    if (s.empty()) return std::nullopt;
    std::size_t i = 0;
    bool neg = false;
    if (s[i] == '+' || s[i] == '-') {
        neg = (s[i] == '-');
        ++i;
    }
    if (i == s.size()) return std::nullopt;
    const std::uint64_t limit = neg ? 2147483648ULL : 2147483647ULL;
    std::uint64_t acc = 0;
    for (; i < s.size(); ++i) {
        const auto ch = static_cast<unsigned char>(s[i]);
        if (ch < '0' || ch > '9') return std::nullopt;
        acc = acc * 10u + static_cast<std::uint64_t>(ch - '0');
        if (acc > limit) return std::nullopt;
    }
    if (neg) {
        if (acc == 2147483648ULL) return std::numeric_limits<std::int32_t>::min();
        return -static_cast<std::int32_t>(acc);
    }
    return static_cast<std::int32_t>(acc);
}

std::vector<ScriptToken> lexScriptLine(std::string_view line, std::size_t pos) {
    std::vector<ScriptToken> tokens;
    while (pos < line.size()) {
        while (pos < line.size() && isHspace(line[pos])) ++pos;
        if (pos == line.size()) break;
        if (line[pos] == '"') {
            const std::size_t start = ++pos;
            while (pos < line.size() && line[pos] != '"') ++pos;
            require(pos < line.size(), "unterminated quote in save script");
            tokens.push_back({std::string(line.substr(start, pos - start)), true});
            ++pos;
            require(pos == line.size() || isHspace(line[pos]),
                    "unexpected character after closing quote");
        } else {
            const std::size_t start = pos;
            while (pos < line.size() && !isHspace(line[pos])) {
                require(line[pos] != '"', "unexpected quote in unquoted token");
                ++pos;
            }
            tokens.push_back({std::string(line.substr(start, pos - start)), false});
        }
    }
    return tokens;
}

std::vector<std::string_view> splitWords(std::string_view line) {
    std::vector<std::string_view> words;
    std::size_t pos = 0;
    while (pos < line.size()) {
        while (pos < line.size() && isHspace(line[pos])) ++pos;
        if (pos == line.size()) break;
        const std::size_t start = pos;
        while (pos < line.size() && !isHspace(line[pos])) ++pos;
        words.push_back(line.substr(start, pos - start));
    }
    return words;
}

} // namespace

SaveScript parseSaveScript(std::string_view text) {
    validateSaveBytes(text);
    const auto lines = splitPhysicalLines(text);
    SaveScript out;
    out.entries.reserve(lines.size());
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const auto line = lines[i];
        std::size_t pos = 0;
        while (pos < line.size() && isHspace(line[pos])) ++pos;
        ScriptEntry entry;
        entry.line = i + 1;
        if (pos == line.size()) {
            entry.kind = ScriptKind::blank;
        } else if (line.size() - pos >= 2 && line[pos] == '-' && line[pos + 1] == '-') {
            entry.kind = ScriptKind::comment;
            entry.comment = std::string(line.substr(pos));
        } else {
            auto tokens = lexScriptLine(line, pos);
            entry.command = std::move(tokens[0].text);
            entry.commandQuoted = tokens[0].quoted;
            entry.args.reserve(tokens.size() - 1);
            for (std::size_t j = 1; j < tokens.size(); ++j)
                entry.args.push_back(std::move(tokens[j]));
            if (!entry.commandQuoted && entry.command == "set") {
                require(entry.args.size() == 2, "malformed set directive arity");
                require(!entry.args[0].quoted, "malformed set key");
                entry.kind = ScriptKind::set;
                entry.setInt = parseSignedInt32(entry.args[1].text);
            } else if (!entry.commandQuoted && entry.command == "bind") {
                require(entry.args.size() == 3, "malformed bind directive arity");
                require(!entry.args[0].quoted, "malformed bind key");
                entry.kind = ScriptKind::bind;
            } else if (!entry.commandQuoted && entry.command == "layout") {
                require(entry.args.size() == 3, "malformed layout directive arity");
                require(!entry.args[0].quoted, "malformed layout key");
                entry.kind = ScriptKind::layout;
            } else {
                entry.kind = ScriptKind::unknown;
            }
        }
        out.entries.push_back(std::move(entry));
    }
    return out;
}

std::vector<SetRecord> findSetRecords(const SaveScript& script, std::string_view key) {
    std::vector<SetRecord> matches;
    for (const auto& entry : script.entries) {
        if (entry.kind == ScriptKind::set && entry.args.size() == 2 && entry.args[0].text == key) {
            matches.push_back({entry.line, entry.args[0].text, entry.args[1], entry.setInt});
        }
    }
    return matches;
}

bool isKnownGameConfigKey(std::string_view key) noexcept {
    for (const std::string_view known : kGameConfigKeys) {
        if (known == key) return true;
    }
    return false;
}

std::vector<SetRecord> findUnknownGameConfigKeys(const SaveScript& script) {
    std::vector<SetRecord> unknown;
    for (const auto& entry : script.entries) {
        if (entry.kind == ScriptKind::set && entry.args.size() == 2 &&
            !isKnownGameConfigKey(entry.args[0].text)) {
            unknown.push_back({entry.line, entry.args[0].text, entry.args[1], entry.setInt});
        }
    }
    return unknown;
}

EpisodeMarker parseEpisodeMarker(std::string_view basename, std::string_view text) {
    require(basename.size() == 8 && basename[0] == 'e' && basename[1] == 'p' &&
                basename[2] >= '1' && basename[2] <= '4' &&
                basename[3] >= '1' && basename[3] <= '3' &&
                basename.substr(4) == ".dat",
            "invalid episode marker basename");
    validateSaveBytes(text);
    const auto lines = splitPhysicalLines(text);
    require(lines.size() == 1, "episode marker must contain one line");
    std::string_view tok = lines[0];
    while (!tok.empty() && isHspace(tok.back())) tok.remove_suffix(1);
    require(tok.size() == 5, "episode marker must be a five-letter ASCII token");
    for (char c : tok)
        require(isAsciiLetter(c), "episode marker must contain ASCII letters only");
    return {basename[2] - '0', basename[3] - '0', std::string(tok)};
}

TrophyDocument parseTrophies(std::string_view text) {
    validateSaveBytes(text);
    const auto lines = splitPhysicalLines(text);
    TrophyDocument doc;
    doc.rawLines.reserve(lines.size());
    for (auto line : lines) doc.rawLines.emplace_back(line);
    if (lines.size() != 6) return doc;

    const auto l0 = splitWords(lines[0]), l1 = splitWords(lines[1]);
    if (l0.size() != 3 || l1.size() != 12 || splitWords(lines[2]).size() != 1 ||
        !splitWords(lines[3]).empty() || splitWords(lines[4]).size() != 1 ||
        !splitWords(lines[5]).empty()) {
        return doc;
    }

    TrophyObserved obs;
    for (std::size_t i = 0; i < 3; ++i) {
        const auto v = parseSignedInt32(l0[i]);
        if (!v) return doc;
        obs.header[i] = *v;
    }
    const auto prefix = parseSignedInt32(l1[0]);
    if (!prefix) return doc;
    obs.rowPrefix = *prefix;
    obs.firstWord = std::string(l1[1]);
    obs.secondWord = std::string(l1[2]);
    for (std::size_t i = 0; i < 9; ++i) {
        const auto v = parseSignedInt32(l1[3 + i]);
        if (!v) return doc;
        obs.rowValues[i] = *v;
    }
    obs.subsequentLines.assign(doc.rawLines.begin() + 2, doc.rawLines.end());
    doc.status = TrophyStatus::observedSixLine;
    doc.observed = std::move(obs);
    return doc;
}

} // namespace pp
