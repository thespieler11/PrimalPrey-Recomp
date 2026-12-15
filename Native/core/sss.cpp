#include "sss.hpp"
#include <algorithm>
#include <charconv>
#include <locale>
#include <optional>
#include <sstream>
#include <stdexcept>

namespace pp::sss {
namespace {
std::string lower(std::string_view text) {
    std::string result(text);
    for (char& c : result) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return result;
}

std::optional<std::int64_t> integer(std::string_view s) {
    if (s.empty()) return {};
    if (s.front() == '+') {
        s.remove_prefix(1);
        if (s.empty() || s.front() == '-') return {};
    }
    std::int64_t n{};
    const auto result = std::from_chars(s.data(), s.data() + s.size(), n);
    if (result.ec == std::errc{} && result.ptr == s.data() + s.size()) return n;
    return {};
}

Value classify(std::string_view s) {
    const auto word = lower(s);
    if (word == "true" || word == "yes") return true;
    if (word == "false" || word == "no") return false;
    if (const auto n = integer(s)) return *n;
    const auto colon = s.find(':');
    if (colon != s.npos) {
        const auto a = integer(s.substr(0, colon));
        const auto b = integer(s.substr(colon + 1));
        if (a && b) return ColonPair{*a, *b};
    }
    if (s.find_first_of(".eE") != s.npos && s.find_first_not_of("0123456789+-.eE") == s.npos) {
        // C++17 standard libraries on the supported hosts differ on floating from_chars.
        std::istringstream input{std::string(s)};
        input.imbue(std::locale::classic());
        double value{};
        if ((input >> std::noskipws >> value) && input.eof()) return value;
    }
    return std::string(s);
}

bool modeled(std::string_view key) {
    // This is an explicit initial field inventory. An unknown key is still parsed.
    if (key == "herdsize" || key == "timeofday" || key == "carnivore" ||
        key == "size" || key == "numneed" || key == "footprintscale" ||
        key == "deathdropsounddelay" || key == "loopsound") return true;
    if (key.size() < 3) return false;
    const auto prefix = key.substr(0, key.size() - 2);
    const auto suffix = key.substr(key.size() - 2);
    if (suffix.find_first_not_of("0123456789") != suffix.npos) return false;
    return (prefix == "footsound" && suffix <= "03") ||
           (prefix == "splashsound" && suffix <= "01") ||
           (prefix == "sound" && suffix <= "10");
}

struct Token {
    std::string_view text;
    bool quoted = false;
    bool closed = true;
};

std::vector<Token> tokenize(std::string_view line, std::vector<std::string>& pieces) {
    std::vector<Token> tokens;
    while (!line.empty()) {
        std::size_t count = 1;
        if (line.front() == ' ' || line.front() == '\t') {
            count = std::min(line.size(), line.find_first_not_of(" \t"));
        } else if (line.substr(0, 2) == "//") {
            count = line.size();
        } else if (line.front() == '"') {
            const auto end = line.find('"', 1);
            const bool closed = end != line.npos;
            count = closed ? end + 1 : line.size();
            tokens.push_back({line.substr(1, count - (closed ? 2 : 1)), true, closed});
        } else if (line.front() == '{' || line.front() == '}') {
            tokens.push_back({line.substr(0, 1)});
        } else {
            count = std::min({line.size(), line.find_first_of(" \t{}\""), line.find("//")});
            tokens.push_back({line.substr(0, count)});
        }
        pieces.emplace_back(line.substr(0, count));
        line.remove_prefix(count);
    }
    return tokens;
}
} // namespace

Document parse(std::string_view text) {
    Document doc;
    enum class State { outside, opening, inside };
    State state = State::outside;
    std::map<std::string, std::size_t> seen;
    std::size_t number = 0;
    const auto invalid = [&](const char* detail) {
        throw std::runtime_error("SSS line " + std::to_string(number) + " " + detail);
    };
    if (text.find('\0') != text.npos) throw std::runtime_error("SSS contains a NUL");
    while (!text.empty()) {
        ++number;
        const auto n = std::min(text.size(), text.find_first_of("\r\n"));
        const auto tokens = tokenize(text.substr(0, n), doc.pieces_);
        text.remove_prefix(n);
        if (!text.empty()) {
            const auto eol = text.substr(0, 2) == "\r\n" ? 2u : 1u;
            doc.pieces_.emplace_back(text.substr(0, eol));
            text.remove_prefix(eol);
        }
        if (tokens.empty()) continue;
        if (tokens.front().quoted) invalid("unexpected literal");
        const auto verb = lower(tokens.front().text);
        if (state == State::outside) {
            if (verb != "object" || tokens.size() < 2 || tokens.size() > 3 ||
                tokens[1].quoted || tokens[1].text.find_first_of("{}") != std::string_view::npos) {
                invalid("expected object name");
            }
            if (tokens.size() == 3 && (tokens[2].quoted || tokens[2].text != "{")) {
                invalid("expected opening brace");
            }
            doc.objects_.push_back({std::string(tokens[1].text), number, {}});
            state = tokens.size() == 3 ? State::inside : State::opening;
            seen.clear();
        } else if (state == State::opening) {
            if (tokens.size() != 1 || verb != "{") invalid("expected opening brace");
            state = State::inside;
        } else if (verb == "}" && tokens.size() == 1) {
            state = State::outside;
        } else {
            if (verb != "set" || tokens.size() != 3 || tokens[1].quoted ||
                tokens[1].text.find_first_of("{}") != std::string_view::npos ||
                (!tokens[2].quoted && (tokens[2].text == "{" || tokens[2].text == "}"))) {
                invalid("expected set key value");
            }
            const auto [it, fresh] = seen.emplace(lower(tokens[1].text), number);
            if (!fresh) doc.diagnostics_.push_back({Warning::duplicateKey, number, it->second});
            if (!tokens[2].closed) doc.diagnostics_.push_back({Warning::unterminatedQuote, number, 0});
            doc.objects_.back().fields.push_back({
                std::string(tokens[1].text), classify(tokens[2].text), tokens[2].quoted, number
            });
        }
    }
    if (state != State::outside) invalid("incomplete object");
    return doc;
}

std::string Document::roundTrip() const {
    std::string result;
    for (const auto& part : pieces_) result += part;
    return result;
}

std::map<std::string, std::size_t> Document::unknownKeys() const {
    std::map<std::string, std::size_t> result;
    for (const auto& object : objects_) {
        for (const auto& field : object.fields) {
            const auto key = lower(field.key);
            if (!modeled(key)) ++result[key];
        }
    }
    return result;
}
} // namespace pp::sss
