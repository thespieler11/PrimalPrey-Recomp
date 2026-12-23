#include "core/catalog.hpp"
#include "assets.hpp"
#include <algorithm>

namespace pp {
namespace {
class CatalogReader {
    struct Slot {
        std::string name;
        bool isClass;
    };
    Reader& input;
    Catalog& catalog;
    std::vector<Slot> slots{{"", false}}; // MFC uses one sequence for types and objects.

    std::string text() {
        const auto size = input.get<std::uint8_t>();
        require(size != 255, "extended catalogue string");
        return std::string(input.take(size), size);
    }

    void opaque(CatalogRecord& record, std::size_t count) {
        const auto at = input.pos;
        input.take(count);
        record.opaque.push_back({at, count});
    }

    CatalogId add(const std::string& name, bool isClass) {
        require(slots.size() < 0x7fff, "extended catalogue index");
        const auto id = static_cast<CatalogId>(slots.size());
        slots.push_back({name, isClass});
        return id;
    }

    CatalogId object(const std::string& expected, unsigned depth) {
        require(depth <= 8, "catalogue nesting limit");
        const auto at = input.pos;
        const auto tag = input.word();
        if (tag == 0xffff) {
            const auto schema = input.word();
            const auto length = input.word();
            const std::string name(input.take(length), length);
            require(name == expected, "catalogue class mismatch");
            const unsigned version = name == "SCatalogItem" || name == "SFrame" ? 3u : 1u;
            require(schema == version, "catalogue schema");
            add(name, true);
        } else if (tag & 0x8000u) {
            const auto id = tag & 0x7fffu;
            require(id < slots.size() && slots[id].isClass && slots[id].name == expected,
                    "invalid catalogue class ID");
        } else {
            require(tag && tag < slots.size() && !slots[tag].isClass && slots[tag].name == expected,
                    "invalid catalogue object ID");
            return static_cast<CatalogId>(tag);
        }

        // A dependency can first declare an item. It must already have an ID
        // before its children are read, even if the root list refers to it later.
        const auto id = add(expected, false);
        auto& record = catalog.records[id]; // std::map keeps references stable during recursion.
        record.className = expected;
        record.offset = at;
        if (expected == "SCatalogItem") {
            item(record, depth);
        } else if (expected == "STextureData") {
            record.strings.push_back(text());
            opaque(record, 16);
        } else if (expected == "SFileFinder" || expected == "SModelFrame") {
            record.strings.push_back(text());
            record.strings.push_back(text());
            opaque(record, expected == "SFileFinder" ? 12 : 22);
        } else if (expected == "SFrame") {
            opaque(record, 4);
            record.strings.push_back(text());
            opaque(record, 51);
        } else {
            throw std::runtime_error("unknown catalogue record");
        }
        return id;
    }

    void list(std::vector<CatalogId>& output, const char* expected, unsigned depth) {
        const auto count = input.word();
        for (unsigned i = 0; i < count; ++i) output.push_back(object(expected, depth));
    }

    void item(CatalogRecord& record, unsigned depth) {
        require(input.dword() == 0, "catalogue item prefix");
        record.kind = input.dword();
        for (int i = 0; i < 3; ++i) record.strings.push_back(text());
        const char* reserved = input.take(14);
        require(std::all_of(reserved, reserved + 14, [](char c) { return c == 0; }),
                "catalogue item common fields");
        if (record.kind != 1 && record.kind != 2 && record.kind != 17) {
            require(input.dword() == 1, "catalogue variant prefix");
        }
        switch (record.kind) {
        case 1:
        case 2:
            opaque(record, 2);
            break;
        case 3:
            record.strings.push_back(text());
            opaque(record, 32);
            list(record.children, "SFrame", depth + 1);
            break;
        case 17:
            record.strings.push_back(text());
            opaque(record, 6);
            break;
        case 19:
            record.strings.push_back(text());
            opaque(record, 19);
            list(record.children, "SModelFrame", depth + 1);
            break;
        case 20: {
            opaque(record, 44);
            record.parameters = std::array<float, 2>{input.real(), input.real()};
            const auto count = input.word();
            for (unsigned i = 0; i < count; ++i) record.strings.push_back(text());
            opaque(record, 2);
            break;
        }
        case 22:
            opaque(record, 4);
            list(record.children, "SFileFinder", depth + 1);
            opaque(record, 2);
            break;
        case 24: {
            list(record.children, "STextureData", depth + 1);
            const auto tags = input.dword();
            require(tags <= 1, "catalogue texture extension");
            opaque(record, 6 + tags * 16);
            break;
        }
        default:
            throw std::runtime_error("unknown catalogue item kind");
        }
        list(record.dependencies, "SCatalogItem", depth + 1);
    }

public:
    CatalogReader(Reader& source, Catalog& result) : input(source), catalog(result) {}

    void read() {
        input.take(4);
        require(input.dword() == 2 && input.get<std::uint8_t>() == 0, "catalogue version");
        for (auto& field : catalog.header) field = text();
        require(input.word() == 0, "catalogue list prefix");
        list(catalog.roots, "SCatalogItem", 0);
        require(!catalog.roots.empty() && input.pos == input.bytes.size(), "catalogue extent");
    }
};
} // namespace

Catalog::Catalog(Reader& input) {
    CatalogReader(input, *this).read();
}
} // namespace pp
