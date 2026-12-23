#include "assets.hpp"
#include "core/catalog.hpp"
#include <iostream>
#include <set>

int main(int argc, char** argv) {
    try {
        pp::require(argc == 2, "expected a private catalogue copy");
        pp::Reader input{pp::fs::path(argv[1])};
        const pp::Catalog catalog(input);
        pp::require(input.pos == 83523 && catalog.records.size() == 1018, "catalogue coverage");
        const std::set<pp::CatalogId> roots(catalog.roots.begin(), catalog.roots.end());
        pp::require(roots.size() == 643 && roots.size() == catalog.roots.size(), "catalogue roots");
        std::map<unsigned, std::size_t> kinds;
        std::map<std::pair<unsigned, unsigned>, std::size_t> edges;
        std::size_t children = 0;
        for (auto id : catalog.roots) {
            const auto& record = catalog.records.at(id);
            pp::require(record.className == "SCatalogItem", "catalogue root class");
            ++kinds[record.kind];
            children += record.children.size();
            for (auto target : record.dependencies) {
                pp::require(roots.count(target) == 1, "catalogue dependency outside roots");
                ++edges[{record.kind, catalog.records.at(target).kind}];
            }
            if (record.kind == 20) {
                pp::require(record.parameters && (*record.parameters)[0] < (*record.parameters)[1],
                            "catalogue float pair");
            }
        }
        pp::require(children == 375 && kinds == decltype(kinds){
            {1,140}, {2,124}, {3,2}, {17,11}, {19,56}, {20,148}, {22,9}, {24,153}
        }, "catalogue item or child census");
        pp::require(edges == decltype(edges){
            {{3,1},1}, {{17,1},11}, {{19,22},56}, {{20,2},145}
        }, "catalogue dependency census");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
