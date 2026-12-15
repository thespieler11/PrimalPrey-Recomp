#include "assets.hpp"
#include "core/sss.hpp"
#include <iostream>
#include <set>

namespace {
using pp::require;
using namespace pp::sss;

void synthetic() {
    const std::string source =
        "\t// comment with a quote \"\r\n"
        "ObJeCt group:one   {\r\n"
        "\tset HerdSize \"3:4\" // keep\r\n"
        "  set Test-1  -1.25e2\n"
        "set Foo \"a//b\\c\"\r"
        "set foo \"0007\"\r\n"
        "set Empty \"\"\n"
        "set Flag YES\n"
        "set Damaged \"missing end\n"
        "set Next 5\n"
        "}\nObject final\n{\nset Other \"tag:with:colon\"\n}";
    const auto doc = parse(source);
    require(doc.roundTrip() == source, "SSS token round trip");
    require(doc.objects().size() == 2 && doc.objects()[0].name == "group:one", "SSS objects");
    const auto& fields = doc.objects()[0].fields;
    require(fields.size() == 8, "SSS field count");
    const auto pair = std::get<ColonPair>(fields.at(0).value);
    require(fields[0].quoted && pair.first == 3 && pair.second == 4, "SSS colon pair");
    require(std::get<double>(fields.at(1).value) == -125., "SSS decimal");
    require(std::get<std::string>(fields.at(2).value) == "a//b\\c", "SSS literal");
    require(std::get<std::int64_t>(fields.at(3).value) == 7, "SSS integer");
    require(std::get<std::string>(fields.at(4).value).empty(), "SSS empty literal");
    require(std::get<bool>(fields.at(5).value), "SSS boolean");
    require(std::get<std::int64_t>(fields.at(7).value) == 5, "SSS recovery");
    require(std::get<std::string>(doc.objects()[1].fields.at(0).value) == "tag:with:colon", "SSS text");
    const auto& issues = doc.diagnostics();
    require(issues.size() == 2 && issues[0].reason == Warning::duplicateKey &&
            issues[0].line == 6 && issues[0].earlierLine == 5, "SSS duplicate location");
    require(issues[1].reason == Warning::unterminatedQuote && issues[1].line == 9, "SSS quote location");
    const auto unknown = doc.unknownKeys();
    require(unknown.at("foo") == 2 && !unknown.count("herdsize"), "SSS unknown keys");
    for (const auto* malformed : {"set x 1", "object", "object x\n{", "object a\n}\n",
                                  "object a {\nset x\n}", "object a {\nset x 1 2\n}",
                                  "object a {\nset x }\n}", "object a {\nobject b\n}"}) {
        bool rejected = false;
        try { (void)parse(malformed); }
        catch (const std::runtime_error&) { rejected = true; }
        require(rejected, "accepted malformed SSS");
    }
}

void corpus(const pp::fs::path& root) {
    std::size_t files = 0, bytes = 0, fields = 0, objects = 0, unknown = 0, pairs = 0;
    std::set<std::string> keys, warnings;
    for (const auto& file : pp::fs::recursive_directory_iterator(root)) {
        auto ext = file.path().extension().string();
        for (char& c : ext) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (ext != ".sss" || file.is_symlink() || !file.is_regular_file()) continue;
        const pp::Reader r(file.path());
        const std::string source(r.bytes.begin(), r.bytes.end());
        const auto doc = parse(source);
        require(source == doc.roundTrip(), "SSS archive round trip");
        ++files;
        bytes += source.size();
        objects += doc.objects().size();
        const auto name = file.path().filename().string();
        for (const auto& object : doc.objects()) {
            fields += object.fields.size();
            for (const auto& field : object.fields) {
                if (std::holds_alternative<ColonPair>(field.value)) ++pairs;
            }
        }
        for (const auto& issue : doc.diagnostics()) {
            const auto description = name + " " + std::to_string(issue.line) +
                (issue.reason == Warning::duplicateKey ? " duplicate " : " quote ") +
                std::to_string(issue.earlierLine);
            require(warnings.insert(description).second, "duplicate diagnostic");
        }
        for (const auto& [key, count] : doc.unknownKeys()) {
            keys.insert(key);
            unknown += count;
            std::cout << name << '\t' << key << '\t' << count << '\n';
        }
    }
    require(files == 14 && bytes == 125494 && objects == 83 && fields == 1851, "SSS inventory");
    require(pairs == 43 && keys.size() == 475 && unknown == 1692, "SSS field classification");
    require(warnings == std::set<std::string>{"Dinosaurs.sss 931 duplicate 929",
            "Missions.sss 565 duplicate 533", "Missions.sss 703 quote 0"}, "SSS diagnostic inventory");
}
} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) synthetic();
        else if (argc == 2) corpus(argv[1]);
        else return 2;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
