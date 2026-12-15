#include "core/motion.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {
namespace fs = std::filesystem;
using namespace pp::sss;

void require(bool ok, const char* msg) { if (!ok) throw std::runtime_error(msg); }

std::string lowerAscii(std::string_view s) {
    std::string out(s);
    for (char& c : out) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

void expectReject(const Object& obj, const char* msg) {
    bool rejected = false;
    try { (void)readMotion(obj); } catch (const std::runtime_error&) { rejected = true; }
    require(rejected, msg);
}

void synthetic() {
    const MotionList corners{1, 5, 20, 12, 30, 42, 47, 67};
    require(interpolateMotion(corners, 18, 1, .25f) == 2.f, "first pair at threshold");
    require(interpolateMotion(corners, 18, 0, .25f) == 18.f, "second pair descending");
    require(interpolateMotion(corners, 19, -1, .25f) == 33.f, "third pair above threshold");
    require(interpolateMotion(corners, 19, 0, .25f) == 52.f, "fourth pair above threshold");
    require(interpolateMotion(corners, 19, 0, 0.f) == 47.f &&
            interpolateMotion(corners, 19, 0, 1.f) == 67.f &&
            interpolateMotion(corners, 19, 0, 1.5f) == 77.f, "endpoints and extrapolation");
    const std::string source =
        "object sampleA {\n  set IgnoreMe \"1:2\"\n  set wAlKsPeEd 3\n  set RUNSPEED 12.5\n"
        "  set walkTurnRate -1.25\n  set RunTurnRate 0\n  set FlightHeight 4.5\n"
        "  set treecoldistance 2\n  set sIzE \"0:1:2:3:4:5:6:2147483647\"\n"
        "  set SIZE \"7:6:5:4:3:2:1:0\"\n  set Weight \"10:20:30:40:50:60:70:80\"\n"
        "  set footprintscale \"1:1:1:1:1:1:1:1\"\n  set HerdRadius \"0:0:0:0:0:0:0:9\"\n"
        "  set Unrelated true\n}\nobject sampleB {\n  set OnlyOther 99\n}\n";
    const auto doc = parse(source);
    require(doc.objects().size() == 2, "synthetic object count");
    const auto a = readMotion(doc.objects()[0]);
    const auto b = readMotion(doc.objects()[1]);
    require(doc.roundTrip() == source && b.empty() && a.size() == 11, "synthetic shape");
    require(a[0].key == MotionKey::walkSpeed && a[0].line == 3 && std::get<double>(a[0].value) == 3.0, "walkSpeed");
    require(a[1].key == MotionKey::runSpeed && a[1].line == 4 && std::get<double>(a[1].value) == 12.5, "runSpeed");
    require(a[2].key == MotionKey::walkTurnRate && a[2].line == 5 && std::get<double>(a[2].value) == -1.25, "walkTurn");
    require(a[3].key == MotionKey::runTurnRate && a[3].line == 6 && std::get<double>(a[3].value) == 0.0, "runTurn");
    require(a[4].key == MotionKey::flightHeight && a[4].line == 7 && std::get<double>(a[4].value) == 4.5, "flight");
    require(a[5].key == MotionKey::treeColDistance && a[5].line == 8 && std::get<double>(a[5].value) == 2.0, "treeCol");
    require(a[6].key == MotionKey::size && a[6].line == 9 &&
            std::get<MotionList>(a[6].value) == MotionList{0, 1, 2, 3, 4, 5, 6, 2147483647}, "first size");
    require(a[7].key == MotionKey::size && a[7].line == 10 &&
            std::get<MotionList>(a[7].value) == MotionList{7, 6, 5, 4, 3, 2, 1, 0}, "second size");
    require(a[8].key == MotionKey::weight && a[8].line == 11 &&
            std::get<MotionList>(a[8].value) == MotionList{10, 20, 30, 40, 50, 60, 70, 80}, "weight");
    require(a[9].key == MotionKey::footPrintScale && a[9].line == 12, "footPrintScale");
    require(a[10].key == MotionKey::herdRadius && a[10].line == 13 &&
            std::get<MotionList>(a[10].value)[7] == 9, "herdRadius");

    for (const auto* bad : {
            "object x {\nset WalkSpeed \"1:2\"\n}", "object x {\nset RunSpeed true\n}",
            "object x {\nset WalkTurnRate \"text\"\n}", "object x {\nset FlightHeight 1e400\n}",
            "object x {\nset TreeColDistance 99999999999999999999\n}",
            "object x {\nset Size \"1:2\"\n}", "object x {\nset Weight 42\n}",
            "object x {\nset FootPrintScale 1.5\n}", "object x {\nset HerdRadius false\n}",
            "object x {\nset Size \"1:2:3:4:5:6:7\"\n}", "object x {\nset Size \"1:2:3:4:5:6:7:8:9\"\n}",
            "object x {\nset Size \"1:2:3:4:5:6:7:8:\"\n}", "object x {\nset Size \"1:2::4:5:6:7:8\"\n}",
            "object x {\nset Weight \"1:2:3:4:5:6:7:-1\"\n}", "object x {\nset Weight \"1:2:3:4:5:6:7:+1\"\n}",
            "object x {\nset FootPrintScale \"1:2:3:4:5:6:7:2147483648\"\n}",
            "object x {\nset HerdRadius \"1:2:3:4:5:6:7:abc\"\n}"}) {
        expectReject(parse(bad).objects().at(0), "accepted malformed motion field");
    }
    for (const double badD : {std::numeric_limits<double>::quiet_NaN(),
                              std::numeric_limits<double>::infinity(),
                              -std::numeric_limits<double>::infinity()}) {
        expectReject(Object{"bad", 1, {{"WalkSpeed", badD, false, 2}}}, "accepted non-finite scalar");
    }
}

void corpus(const fs::path& root) {
    fs::path target;
    std::size_t matches = 0;
    for (const auto& entry : fs::recursive_directory_iterator(root)) {
        if (!entry.is_symlink() && entry.is_regular_file() &&
            lowerAscii(entry.path().filename().string()) == "dinosaurs.sss") {
            target = entry.path();
            ++matches;
        }
    }
    require(matches == 1, "expected one Dinosaurs.sss");
    require(fs::file_size(target) <= 1024 * 1024, "unexpected script size");
    std::ifstream input(target, std::ios::binary);
    require(static_cast<bool>(input), "open Dinosaurs.sss");
    const std::string source((std::istreambuf_iterator<char>(input)), {});
    require(!input.bad(), "read Dinosaurs.sss");

    const auto doc = parse(source);
    require(doc.objects().size() == 12, "object count");
    std::map<MotionKey, std::size_t> counts;
    std::size_t withMotion = 0, scalars = 0, lists = 0, components = 0;
    std::size_t dupObjects = 0, dupSize = 0, dupOther = 0, dupFirst = 0, dupSecond = 0;
    for (const auto& object : doc.objects()) {
        const auto view = readMotion(object);
        if (!view.empty()) ++withMotion;
        std::map<MotionKey, std::size_t> seenLine;
        std::size_t prevLine = 0;
        bool hadDup = false;
        for (const auto& rec : view) {
            require(rec.line > prevLine, "record line order");
            prevLine = rec.line;
            ++counts[rec.key];
            if (std::holds_alternative<double>(rec.value)) ++scalars;
            else { ++lists; components += std::get<MotionList>(rec.value).size(); }
            if (const auto [it, fresh] = seenLine.emplace(rec.key, rec.line); !fresh) {
                hadDup = true;
                if (rec.key == MotionKey::size) { ++dupSize; dupFirst = it->second; dupSecond = rec.line; }
                else ++dupOther;
            }
        }
        if (hadDup) ++dupObjects;
    }
    require(doc.roundTrip() == source && withMotion == 10, "round trip and active objects");
    require(counts[MotionKey::walkSpeed] == 10 && counts[MotionKey::runSpeed] == 10 &&
            counts[MotionKey::walkTurnRate] == 10 && counts[MotionKey::runTurnRate] == 10 &&
            counts[MotionKey::flightHeight] == 2 && counts[MotionKey::treeColDistance] == 7, "scalar counts");
    require(counts[MotionKey::size] == 11 && counts[MotionKey::weight] == 10 &&
            counts[MotionKey::footPrintScale] == 10 && counts[MotionKey::herdRadius] == 3, "list counts");
    require(scalars == 49 && lists == 34 && components == 272 && scalars + lists == 83, "totals");
    require(dupObjects == 1 && dupSize == 1 && dupOther == 0, "duplicate counts");
    require(doc.diagnostics().size() == 1 && doc.diagnostics()[0].reason == Warning::duplicateKey &&
            doc.diagnostics()[0].earlierLine == dupFirst && doc.diagnostics()[0].line == dupSecond, "dup lines");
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
