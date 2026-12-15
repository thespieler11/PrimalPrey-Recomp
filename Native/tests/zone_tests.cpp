#include "core/zone.hpp"
#include <iostream>
#include <set>

namespace {
void check(const pp::fs::path& path, bool gallery) {
    pp::Reader reader(path);
    const pp::ZoneMap map(reader);
    pp::require(map.actors.size() == 28 && map.sections.size() == 12, "zone sections");
    pp::require(map.placements.size() == (gallery ? 18u : 41u), "zone placements");
    pp::require(map.vertices.size() == (gallery ? 4889u : 22598u) &&
                map.triangles.size() == (gallery ? 7789u : 43806u), "zone geometry");
    std::size_t links = 0, layers = 0;
    for (const auto& cell : map.cells) links += cell.size();
    for (const auto& face : map.triangles) layers += face.layers.size();
    pp::require(links == (gallery ? 17670u : 94337u) &&
                layers == (gallery ? 7789u : 105657u), "zone links or layers");
    const auto spawn = map.header.terrainStart();
    const auto starts = map.playerStarts();
    pp::require(starts.size() == 1 && starts[0].actorIndex == 0, "PlayerStart selection candidates");
    const auto& initial = starts.front();
    pp::require(initial.position.x == spawn.x && initial.position.z == spawn.z &&
                initial.position.y == 0.f && spawn.y != 0.f &&
                initial.angles.x == 0.f && initial.angles.y == 0.f && initial.angles.z == 0.f,
                "PlayerStart construction and stored height");
    const auto hits = map.surfaces(spawn.x, spawn.z);
    pp::require(hits.size() == 1 && hits[0].code == 7 &&
                hits[0].face == (gallery ? 2308u : 12808u), "spawn triangle");
    const auto gap = spawn.y - hits[0].y;
    pp::require(std::abs(gap - (gallery ? 10.357649 : 3.143102)) < 0.00001, "spawn height gap");
    const auto& indices = map.triangles.at(hits[0].face).vertices;
    std::set<unsigned> neighbors;
    for (unsigned i = 0; i < 3; ++i) {
        const auto& a = map.vertices.at(indices[i]).position;
        const auto& b = map.vertices.at(indices[(i + 1) % 3]).position;
        const auto mid = map.surfaces((double(a.x) + b.x) * .5, (double(a.z) + b.z) * .5);
        unsigned count = 0;
        for (const auto& surface : mid) {
            if (surface.code == 7 && std::abs(surface.y - (double(a.y) + b.y) * .5) < 1e-7) {
                ++count;
                if (surface.face != hits[0].face) neighbors.insert(surface.face);
            }
        }
        pp::require(count == 2 && neighbors.size() == i + 1, "spawn edge continuity");
    }
    const std::set<unsigned> expected = gallery ? std::set<unsigned>{2192, 2228, 2302}
                                                 : std::set<unsigned>{12803, 12809, 12815};
    pp::require(neighbors == expected, "spawn neighbors");
    std::cout << path.filename() << " faces " << map.triangles.size() << " spawn gap " << gap << '\n';
}
} // namespace

int main(int argc, char** argv) {
    try {
        pp::require(argc == 2, "expected a private directory of ZON copies");
        const pp::fs::path dir(argv[1]);
        check(dir / "cretaceous13.zon", false);
        check(dir / "cretaceous24.zon", false);
        check(dir / "trophy_gallery.ZON", true);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
