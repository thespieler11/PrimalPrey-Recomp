#include "motion.hpp"
#include <charconv>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace pp::sss {
namespace {
struct KeySpec { MotionKey key; bool list; };

std::string lowerAscii(std::string_view text) {
    std::string out(text);
    for (char& c : out) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::optional<KeySpec> classifyKey(std::string_view key) {
    const auto k = lowerAscii(key);
    if (k == "walkspeed") return KeySpec{MotionKey::walkSpeed, false};
    if (k == "runspeed") return KeySpec{MotionKey::runSpeed, false};
    if (k == "walkturnrate") return KeySpec{MotionKey::walkTurnRate, false};
    if (k == "runturnrate") return KeySpec{MotionKey::runTurnRate, false};
    if (k == "flightheight") return KeySpec{MotionKey::flightHeight, false};
    if (k == "treecoldistance") return KeySpec{MotionKey::treeColDistance, false};
    if (k == "size") return KeySpec{MotionKey::size, true};
    if (k == "weight") return KeySpec{MotionKey::weight, true};
    if (k == "footprintscale") return KeySpec{MotionKey::footPrintScale, true};
    if (k == "herdradius") return KeySpec{MotionKey::herdRadius, true};
    return std::nullopt;
}

[[noreturn]] void fail(std::size_t line, const char* detail) {
    throw std::runtime_error("SSS motion line " + std::to_string(line) + " " + detail);
}

double parseScalar(const Field& field) {
    if (const auto* n = std::get_if<std::int64_t>(&field.value)) return static_cast<double>(*n);
    if (const auto* d = std::get_if<double>(&field.value)) {
        if (!std::isfinite(*d)) fail(field.line, "non-finite scalar");
        return *d;
    }
    fail(field.line, "expected decimal scalar");
}

MotionList parseList(const Field& field) {
    const auto* text = std::get_if<std::string>(&field.value);
    if (!text) fail(field.line, "expected eight-integer list");
    MotionList out{};
    std::string_view rest(*text);
    for (std::size_t i = 0; i < out.size(); ++i) {
        const auto sep = rest.find(':');
        const bool last = (i + 1 == out.size());
        if (last ? (sep != rest.npos) : (sep == rest.npos)) fail(field.line, "expected eight components");
        const auto part = last ? rest : rest.substr(0, sep);
        if (part.empty() || part.front() < '0' || part.front() > '9') fail(field.line, "expected unsigned int");
        std::int32_t value{};
        const auto [ptr, ec] = std::from_chars(part.data(), part.data() + part.size(), value);
        if (ec != std::errc{} || ptr != part.data() + part.size()) fail(field.line, "invalid int32 component");
        out[i] = value;
        if (!last) rest.remove_prefix(sep + 1);
    }
    return out;
}
} // namespace

MotionView readMotion(const Object& object) {
    MotionView records;
    for (const auto& field : object.fields) {
        const auto spec = classifyKey(field.key);
        if (!spec) continue;
        MotionValue value = spec->list ? MotionValue{parseList(field)} : MotionValue{parseScalar(field)};
        records.push_back({spec->key, value, field.line});
    }
    return records;
}

float interpolateMotion(const MotionList& values, std::int32_t selector,
                        std::int32_t field1C0, float factor1D4) noexcept {
    // 0044E9E4, 0044EAB4, 0044EB28. A zero field selects the second pair
    // of the selected half. The multiply at 0044EBA1 has no local clamp.
    const unsigned first = (selector > 18 ? 4u : 0u) + (field1C0 == 0 ? 2u : 0u);
    const double a = static_cast<float>(values[first]);
    const double b = static_cast<float>(values[first + 1]);
    return static_cast<float>(a + (b - a) * factor1D4);
}
} // namespace pp::sss
