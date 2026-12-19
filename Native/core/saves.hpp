#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pp {

inline constexpr std::size_t kMaxSaveInputBytes = 1024u * 1024u;

// PrimalPrey.exe SGameConfig key table (0x005F4E34..0x005F4E5F).
inline constexpr std::array<std::string_view, 11> kGameConfigKeys = {
    "sys_data",
    "sys_exec",
    "sys_ui",
    "last_episode",
    "last_mission",
    "last_hunter",
    "ambient_animals",
    "game_res_width",
    "game_res_height",
    "game_default_quality",
    "game_mouse_sensitivity",
};
enum class ScriptKind { blank, comment, set, bind, layout, unknown };
struct ScriptToken { std::string text; bool quoted = false; };
struct ScriptEntry {
    ScriptKind kind = ScriptKind::unknown;
    std::size_t line = 0; // 1-based physical line number
    std::string command;  // original token for set/bind/layout/unknown
    bool commandQuoted = false;
    std::string comment;  // raw "--..." text for comment lines
    std::vector<ScriptToken> args;
    std::optional<std::int32_t> setInt; // exact signed decimal int32 for set
};
struct SaveScript { std::vector<ScriptEntry> entries; };
struct SetRecord {
    std::size_t line = 0; // 1-based physical line number
    std::string key;
    ScriptToken value;
    std::optional<std::int32_t> setInt; // exact signed decimal int32 when numeric
};
struct EpisodeMarker {
    int firstDigit = 0;  // 1..4
    int secondDigit = 0; // 1..3
    std::string token;   // opaque 5-letter ASCII token
};
enum class TrophyStatus { observedSixLine, unsupported };
struct TrophyObserved {
    std::array<std::int32_t, 3> header{};
    std::int32_t rowPrefix = 0;
    std::string firstWord, secondWord;
    std::array<std::int32_t, 9> rowValues{};
    std::vector<std::string> subsequentLines; // lines 3..6 as owned raw text
};
struct TrophyDocument {
    TrophyStatus status = TrophyStatus::unsupported;
    std::optional<TrophyObserved> observed;
    std::vector<std::string> rawLines; // all physical lines in order
};

// Pure read-only parsers on in-memory text. Never open files.
// Reject >1 MiB, embedded NUL, unsupported control bytes, bare CR,
// unmatched quotes, and malformed known directives via pp::require.
SaveScript parseSaveScript(std::string_view text);
// Return all `set` records matching `key` exactly (case-sensitive) in source
// order with 1-based line provenance, including nonnumeric values.
// No duplicate precedence assumptions are applied.
std::vector<SetRecord> findSetRecords(const SaveScript& script, std::string_view key);
// Returns true if key matches one of the 11 SGameConfig keys (0x005F4E34..0x005F4E5F).
bool isKnownGameConfigKey(std::string_view key) noexcept;
// Returns `set` records in source order whose key is not in kGameConfigKeys.
std::vector<SetRecord> findUnknownGameConfigKeys(const SaveScript& script);
EpisodeMarker parseEpisodeMarker(std::string_view basename, std::string_view text);
TrophyDocument parseTrophies(std::string_view text);

} // namespace pp
