#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace pp {
struct Reader;
using CatalogId = std::uint16_t;

struct CatalogRecord {
    struct Span { std::size_t offset, length; };
    std::size_t offset = 0;
    std::string className;
    std::uint32_t kind = 0; // Only SCatalogItem has a kind.
    std::vector<std::string> strings;
    std::vector<CatalogId> children;
    std::vector<CatalogId> dependencies;
    std::optional<std::array<float, 2>> parameters;
    std::vector<Span> opaque; // Byte ranges in the private source, never file paths to open.
};

struct Catalog {
    std::array<std::string, 3> header;
    std::map<CatalogId, CatalogRecord> records;
    std::vector<CatalogId> roots;
    explicit Catalog(Reader& input);
};
} // namespace pp
