#include "assets.hpp"
#include "core/saves.hpp"
#include <array>
#include <limits>
#include <stdexcept>
#include <string>

namespace {
template <class Fn>
void expectThrow(Fn&& fn, const char* msg) {
    bool threw = false;
    try { fn(); } catch (const std::runtime_error&) { threw = true; }
    pp::require(threw, msg);
}

void testConfigAndPrefs() {
    const std::string cfg =
        "-- synthetic \"comment\" \xC3\xA9\r\n"
        "   \r\n"
        "set DupKey \"007\"  \r\n"
        "set DupKey \"-0042\"\n"
        "set MinInt \"-2147483648\"\r\n"
        "set MaxInt \"2147483647\"\r\n"
        "set OverInt \"2147483648\"\r\n"
        "set RawPath \"dir\\sub\\\"\r\n"
        "set EmptyVal \"\"\r\n"
        "bind KeyOne \"act one\" \"\"\r\n"
        "bind KeyTwo \"act two\" \"act three\"\r\n"
        "CustomCmd \"arg \xC3\xB1\" rawArg \"\"";

    const auto doc = pp::parseSaveScript(cfg);
    pp::require(doc.entries.size() == 12, "config entry count");
    pp::require(doc.entries[0].kind == pp::ScriptKind::comment && doc.entries[0].line == 1 &&
                    doc.entries[0].comment == "-- synthetic \"comment\" \xC3\xA9",
                "comment preserved");
    pp::require(doc.entries[1].kind == pp::ScriptKind::blank && doc.entries[1].line == 2,
                "blank preserved");
    pp::require(doc.entries[2].kind == pp::ScriptKind::set &&
                    doc.entries[2].args[0].text == "DupKey" &&
                    doc.entries[2].args[1].text == "007" && doc.entries[2].args[1].quoted &&
                    doc.entries[2].setInt == 7,
                "set leading zeros");
    pp::require(doc.entries[3].kind == pp::ScriptKind::set && doc.entries[3].line == 4 &&
                    doc.entries[3].args[1].text == "-0042" && doc.entries[3].setInt == -42,
                "duplicate set preserved");
    pp::require(doc.entries[4].setInt == std::numeric_limits<std::int32_t>::min(), "int32 min");
    pp::require(doc.entries[5].setInt == std::numeric_limits<std::int32_t>::max(), "int32 max");
    pp::require(!doc.entries[6].setInt.has_value(), "int32 overflow rejected");
    pp::require(doc.entries[7].args[1].text == "dir\\sub\\", "backslash not escape");
    pp::require(doc.entries[8].args[1].text.empty() && doc.entries[8].args[1].quoted &&
                    !doc.entries[8].setInt.has_value(),
                "empty quoted set");
    pp::require(doc.entries[9].kind == pp::ScriptKind::bind &&
                    doc.entries[9].args[1].text == "act one" &&
                    doc.entries[9].args[2].text.empty() && doc.entries[9].args[2].quoted,
                "bind empty second");
    pp::require(doc.entries[10].kind == pp::ScriptKind::bind &&
                    doc.entries[10].args[2].text == "act three",
                "bind nonempty second");
    pp::require(doc.entries[11].kind == pp::ScriptKind::unknown && doc.entries[11].line == 12 &&
                    doc.entries[11].command == "CustomCmd" && doc.entries[11].args.size() == 3 &&
                    doc.entries[11].args[0].text == "arg \xC3\xB1" &&
                    doc.entries[11].args[2].text.empty(),
                "unknown preserved");

    const auto prefs = pp::parseSaveScript("set FlagA 1\r\nlayout SlotA a:b name.ext:c\r\n");
    pp::require(prefs.entries.size() == 2 && prefs.entries[0].kind == pp::ScriptKind::set &&
                    !prefs.entries[0].args[1].quoted && prefs.entries[0].setInt == 1 &&
                    prefs.entries[1].kind == pp::ScriptKind::layout &&
                    prefs.entries[1].args[0].text == "SlotA" &&
                    prefs.entries[1].args[1].text == "a:b" &&
                    prefs.entries[1].args[2].text == "name.ext:c",
                "prefs parsed");

    expectThrow([] { pp::parseSaveScript("set K \"unterminated"); }, "unmatched quote");
    expectThrow([] { pp::parseSaveScript("set K \"a\\\"b\""); }, "backslash does not escape quote");
    expectThrow([] { pp::parseSaveScript("set K\"x \"v\""); }, "quote in unquoted token");
    expectThrow([] { pp::parseSaveScript("set K"); }, "short set");
    expectThrow([] { pp::parseSaveScript("set K \"1\" \"2\""); }, "long set");
    expectThrow([] { pp::parseSaveScript("set \"K\" \"1\""); }, "quoted set key");
    expectThrow([] { pp::parseSaveScript("bind K \"a\""); }, "short bind");
    expectThrow([] { pp::parseSaveScript("layout K a:b"); }, "short layout");
    expectThrow([] { pp::parseSaveScript(std::string("set K \"a\0b\"", 11)); }, "nul rejected");
    expectThrow([] { pp::parseSaveScript("set K \"a\x07\""); }, "control rejected");
    expectThrow([] { pp::parseSaveScript("set K \"a\"\r"); }, "bare cr rejected");
    expectThrow([] { pp::parseSaveScript(std::string(pp::kMaxSaveInputBytes + 1, ' ')); },
                "oversize rejected");
}

void testEpisodeMarkers() {
    for (int first = 1; first <= 4; ++first) {
        for (int second = 1; second <= 3; ++second) {
            const auto name = "ep" + std::to_string(first) + std::to_string(second) + ".dat";
            const auto value = pp::parseEpisodeMarker(name, "Dummy\r\n");
            pp::require(value.firstDigit == first && value.secondDigit == second,
                        "episode digit mapping");
        }
    }
    const auto a = pp::parseEpisodeMarker("ep11.dat", "AbCdE\r\n");
    pp::require(a.firstDigit == 1 && a.secondDigit == 1 && a.token == "AbCdE", "ep crlf");
    const auto b = pp::parseEpisodeMarker("ep43.dat", "vwxyz\n");
    pp::require(b.firstDigit == 4 && b.secondDigit == 3 && b.token == "vwxyz", "ep lf");
    const auto c = pp::parseEpisodeMarker("ep23.dat", "PqRsT  ");
    pp::require(c.firstDigit == 2 && c.secondDigit == 3 && c.token == "PqRsT", "ep no newline");

    expectThrow([] { pp::parseEpisodeMarker("ep01.dat", "ABCDE\r\n"); }, "ep digit1 low");
    expectThrow([] { pp::parseEpisodeMarker("ep51.dat", "ABCDE\r\n"); }, "ep digit1 high");
    expectThrow([] { pp::parseEpisodeMarker("ep14.dat", "ABCDE\r\n"); }, "ep digit2 high");
    expectThrow([] { pp::parseEpisodeMarker("dir/ep11.dat", "ABCDE\r\n"); }, "ep path");
    expectThrow([] { pp::parseEpisodeMarker("ep11.dat", "ABCD\r\n"); }, "ep short");
    expectThrow([] { pp::parseEpisodeMarker("ep11.dat", "AB1DE\r\n"); }, "ep nonletter");
    expectThrow([] { pp::parseEpisodeMarker("ep11.dat", "ABCDE\r\n\r\n"); }, "ep extra line");
}

void testTrophies() {
    const std::string valid = "1 2 3\r\n10 Word\xC3\xA9 TokenB 1 2 3 4 5 6 7 8 9\r\n"
                              "MarkA \r\n\r\nMarkB \r\n\r\n";
    const auto doc = pp::parseTrophies(valid);
    pp::require(doc.status == pp::TrophyStatus::observedSixLine && doc.observed.has_value(),
                "observed trophies");
    pp::require(doc.observed->header == std::array<std::int32_t, 3>{1, 2, 3} &&
                    doc.observed->rowPrefix == 10 && doc.observed->firstWord == "Word\xC3\xA9" &&
                    doc.observed->secondWord == "TokenB" &&
                    doc.observed->rowValues ==
                        std::array<std::int32_t, 9>{1, 2, 3, 4, 5, 6, 7, 8, 9},
                "trophy typed rows");
    pp::require(doc.observed->subsequentLines ==
                    std::vector<std::string>{"MarkA ", "", "MarkB ", ""},
                "trophy subsequent lines");

    const auto future = pp::parseTrophies("1 2 3\n4 A B 1 2 3 4 5 6 7 8 9\nX \n\nY \n\nZ");
    pp::require(future.status == pp::TrophyStatus::unsupported && !future.observed.has_value() &&
                    future.rawLines.size() == 7 && future.rawLines[6] == "Z",
                "future trophy layout preserved");

    const auto badInt = pp::parseTrophies("1 2 9999999999\n4 A B 1 2 3 4 5 6 7 8 9\nX \n\nY \n\n");
    pp::require(badInt.status == pp::TrophyStatus::unsupported && badInt.rawLines.size() == 6,
                "overflow trophy unsupported");

    expectThrow([] { pp::parseTrophies("1 2 3\x01\n"); }, "trophy control rejected");
}

void testSetLookup() {
    const std::string text =
        "-- set CamKey \"999\"\r\n"
        "set CamKey \"10\"\r\n"
        "set camkey \"20\"\r\n"
        "bind CamKey \"look\" \"\"\r\n"
        "layout CamKey a:b c:d\r\n"
        "\"set\" CamKey \"30\"\r\n"
        "set CamKey \"smooth\"\r\n"
        "set CamKey 42\r\n"
        "set OtherKey \"1\"\r\n"
        "set CamKey \"\"\r\n";

    const auto doc = pp::parseSaveScript(text);

    // Duplicates in source order with line provenance, including nonnumeric and empty values.
    const auto dups = pp::findSetRecords(doc, "CamKey");
    pp::require(dups.size() == 4, "duplicate set count");
    pp::require(dups[0].line == 2 && dups[0].key == "CamKey" &&
                    dups[0].value.text == "10" && dups[0].value.quoted && dups[0].setInt == 10,
                "first duplicate");
    pp::require(dups[1].line == 7 && dups[1].key == "CamKey" &&
                    dups[1].value.text == "smooth" && dups[1].value.quoted &&
                    !dups[1].setInt.has_value(),
                "nonnumeric duplicate");
    pp::require(dups[2].line == 8 && dups[2].key == "CamKey" &&
                    dups[2].value.text == "42" && !dups[2].value.quoted && dups[2].setInt == 42,
                "unquoted numeric duplicate");
    pp::require(dups[3].line == 10 && dups[3].key == "CamKey" &&
                    dups[3].value.text.empty() && dups[3].value.quoted &&
                    !dups[3].setInt.has_value(),
                "empty duplicate");

    // Case-sensitive exact-key matching.
    const auto lower = pp::findSetRecords(doc, "camkey");
    pp::require(lower.size() == 1 && lower[0].line == 3 && lower[0].value.text == "20" &&
                    lower[0].setInt == 20,
                "case-sensitive match");

    // Absent key.
    pp::require(pp::findSetRecords(doc, "MissingKey").empty(), "absent key");
    pp::require(pp::findSetRecords(doc, "Cam").empty(), "prefix does not match");

    // Non-set entries only (bind/layout/comment/quoted set) produce no matches.
    const auto nonSet = pp::parseSaveScript(
        "-- set OnlyNonSet \"1\"\n"
        "bind OnlyNonSet \"a\" \"\"\n"
        "layout OnlyNonSet a:b c:d\n"
        "\"set\" OnlyNonSet \"2\"\n"
        "CustomCmd OnlyNonSet \"3\"\n");
    pp::require(pp::findSetRecords(nonSet, "OnlyNonSet").empty(), "non-set excluded");

    // Roundtrip: re-serialize matched records as set lines, re-parse, and verify equality.
    std::string serialized;
    for (const auto& rec : dups) {
        serialized += "set " + rec.key + " ";
        if (rec.value.quoted) {
            serialized += "\"" + rec.value.text + "\"";
        } else {
            serialized += rec.value.text;
        }
        serialized += "\n";
    }
    const auto reparsed = pp::parseSaveScript(serialized);
    const auto roundtrip = pp::findSetRecords(reparsed, "CamKey");
    pp::require(roundtrip.size() == dups.size(), "roundtrip count");
    for (std::size_t i = 0; i < dups.size(); ++i) {
        pp::require(roundtrip[i].line == i + 1 && roundtrip[i].key == dups[i].key &&
                        roundtrip[i].value.text == dups[i].value.text &&
                        roundtrip[i].value.quoted == dups[i].value.quoted &&
                        roundtrip[i].setInt == dups[i].setInt,
                    "roundtrip record preserved");
    }
}

void testGameConfigKeys() {
    for (const std::string_view key : pp::kGameConfigKeys) {
        pp::require(pp::isKnownGameConfigKey(key), "known SGameConfig key");
    }
    pp::require(!pp::isKnownGameConfigKey("SYS_DATA"), "SGameConfig key match is case-sensitive");
    pp::require(!pp::isKnownGameConfigKey("custom_extra_key"), "unknown key rejected");

    const auto doc = pp::parseSaveScript(
        "set sys_data \"data\"\n"
        "set custom_foo \"1\"\n"
        "set game_res_width 1024\n"
        "set custom_bar 2\n"
        "bind custom_bind \"fire\" \"\"\n");
    const auto unknown = pp::findUnknownGameConfigKeys(doc);
    pp::require(unknown.size() == 2u, "two unknown config keys");
    pp::require(unknown[0].line == 2u && unknown[0].key == "custom_foo", "first unknown key");
    pp::require(unknown[1].line == 4u && unknown[1].key == "custom_bar" &&
                    unknown[1].setInt == 2,
                "second unknown key");
}

} // namespace

int main() {
    testConfigAndPrefs();
    testEpisodeMarkers();
    testTrophies();
    testSetLookup();
    testGameConfigKeys();
    return 0;
}
