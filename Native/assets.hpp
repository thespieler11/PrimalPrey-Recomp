#pragma once
#include "core/geometry.hpp"
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace pp {
namespace fs = std::filesystem;

inline void require(bool ok, const char* msg) {
    if (!ok) throw std::runtime_error(msg);
}

struct Reader {
    std::vector<char> bytes;
    std::size_t pos = 0;

    explicit Reader(const fs::path& file);
    explicit Reader(std::vector<char> input) : bytes(std::move(input)) {
        require(bytes.size() <= 64000000, "oversize asset");
    }

    const char* take(std::size_t size) {
        require(pos <= bytes.size() && size <= bytes.size() - pos, "truncated record");
        if (size == 0) return "";
        pos += size;
        return bytes.data() + pos - size;
    }

    template<class T> T get() {
        T value;
        std::memcpy(&value, take(sizeof value), sizeof value);
        return value;
    }
    unsigned word() { return get<std::uint16_t>(); }
    unsigned dword() { return get<std::uint32_t>(); }
    float real() {
        const float value = get<float>();
        require(std::isfinite(value) && std::abs(value) < 1e8f, "invalid float");
        return value;
    }
    std::string str() {
        const auto n = word();
        return std::string(take(n), n);
    }
    void magic(const char* s) { require(std::string(take(4), 4) == s, "wrong signature"); }
};

struct Face { unsigned idx[3], group; float uv[6]; };
struct FrameInfo {
    std::array<std::uint32_t, 2> prefix{};
    std::string name;
    std::vector<std::uint8_t> groupBytes;
};
struct Clip {
    std::string name;
    std::vector<unsigned> keys;
    std::vector<float> duration;
    std::array<std::uint32_t, 2> prefix{};
};
struct Skin {
    unsigned w = 0, h = 0;
    std::vector<unsigned> pixels;
};
struct Model {
    std::vector<std::vector<std::pair<unsigned, std::string>>> groupskins;
    std::vector<Skin> skin;
    std::vector<Face> faces;
    std::vector<std::string> textures;
    std::vector<std::vector<Point>> frames;
    std::vector<Clip> clips;
    std::vector<FrameInfo> frameInfo;
    std::vector<std::string> groupNames;
    std::vector<std::uint32_t> groupFlags0;
    std::vector<std::uint32_t> groupFlags1;
    explicit Model(Reader& r);
};
struct Zone {
    unsigned width, height;
    float scale;
    std::vector<std::pair<std::string, std::string>> tags;
    Point origin, start; // start retains the file order used by the header-only verifier.
    std::size_t firstSection = 0;
    Point terrainStart() const noexcept { return {start.x, start.z, start.y}; }
    explicit Zone(Reader& r);
};

Skin texture(Reader& r);
void bind(Model& m, const fs::path& dir);
} // namespace pp
