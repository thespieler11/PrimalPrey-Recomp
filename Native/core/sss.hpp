#pragma once
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace pp::sss {
// The separator is lexical. A time of day and a herd size do not have the same units.
struct ColonPair { std::int64_t first, second; };
using Value = std::variant<std::string, std::int64_t, double, bool, ColonPair>;

struct Field {
    std::string key;
    Value value;
    bool quoted;
    std::size_t line;
};
struct Object {
    std::string name;
    std::size_t line;
    std::vector<Field> fields;
};
enum class Warning { duplicateKey, unterminatedQuote };
struct Diagnostic {
    Warning reason;
    std::size_t line;
    std::size_t earlierLine; // zero unless this is a duplicate
};

class Document {
public:
    const std::vector<Object>& objects() const noexcept { return objects_; }
    const std::vector<Diagnostic>& diagnostics() const noexcept { return diagnostics_; }
    std::string roundTrip() const;
    // Keys are compared in ASCII lower case. Report all unmodeled occurrences.
    std::map<std::string, std::size_t> unknownKeys() const;

private:
    friend Document parse(std::string_view);
    std::vector<Object> objects_;
    std::vector<Diagnostic> diagnostics_;
    std::vector<std::string> pieces_;
};

// Read-only. Ill-formed structure throws with a line number. An unclosed string
// is confined to one line, so a single damaged field cannot consume later objects.
Document parse(std::string_view text);
} // namespace pp::sss
